// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/stores.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/functional/function_ref.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/equivalence/crux_proofs.h"
#include "bedrock/equivalence/intrinsics.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/member_changes.h"
#include "bedrock/equivalence/places.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

// source: LLVM's getelementptr: the address, and how many of the type it is
// behind that. What follows goes into the type.
constexpr size_t kFirstIndex = 1;
// source: C's char on every target of ours, 8 bits.
constexpr int kByte = 8;

// Where an address is from, as a function sees it: one of these, a parameter,
// or a variable of the function.
using Origin = size_t;
constexpr Origin kMember = 0;  // the function names the member
constexpr Origin kBytes = 1;   // it is made from bytes or a number
// It is from memory, from a call that is not followed, or of something else
// that has a name. So it may be any but that of a variable of the function.
constexpr Origin kElsewhere = 2;
constexpr Origin kFirstParameter = kElsewhere + 1;
using Origins = absl::btree_set<Origin>;

// What a function and those that it calls do with an address.
struct Uses {
  absl::btree_set<std::string> stores = {};  // the functions that store there
  absl::btree_set<std::string> left = {};    // what to prove, as it goes on
  bool is_returned = false;
  // It is taken for that of something else: a struct that may not be there.
  bool is_renamed = false;
};

bool IsByte(TypeRef type) {
  return type->kind == Type::Kind::kInteger && type->bits == kByte;
}

bool IsZero(const Value &value) {
  return value.kind == Value::Kind::kNumber && value.number == 0;
}

// Whether an address is, or may be, in a value of `type`.
// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as types are in types.
bool HasAddress(TypeRef type) {
  return type->kind == Type::Kind::kPointer ||
         absl::c_any_of(type->members, HasAddress);
}

// Whether an argument has a promise that begins with `what`.
bool IsPromised(const Value &argument, std::string_view what) {
  return absl::c_any_of(argument.promises, [&](const std::string &promise) {
    return promise.starts_with(what);
  });
}

// Whether it is C's function that fills memory, or that copies it, and not
// LLVM's. source: C17, 7.24, and the names of the kernel for the same.
bool IsCopyOfC(std::string_view name) {
  return name == "memcpy" || name == "__memcpy" || name == "memmove" ||
         name == "__memmove";
}

// Whether the intrinsic gives back the address that it is given.
bool GivesBack(std::string_view intrinsic) {
  return intrinsic.starts_with("llvm.launder.") ||
         intrinsic.starts_with("llvm.expect.") ||
         intrinsic.starts_with("llvm.threadlocal.address.");
}

class Reader {
 public:
  Reader(const Module &module, TypeRef type, size_t member)
      : module_(module),
        places_(module),
        cell_(places_.Member(type, member)),
        member_(type->members[member]) {}

  // Whether nothing can say what the member is.
  bool IsUnknown() const { return !cell_.has_value(); }
  MemberStores Read() {
    stores_.assumed = {"names", "objects"};
    if (!module_.assembly.empty()) {
      stores_.assumed.emplace(kAssemblyOfFiles);
    }
    stores_.assumed.merge(OnlyDefinitions(module_));
    for (const std::string &name : module_.stand_ins) {
      stores_.assumed.merge(
          RestsOn(module_.crux_proofs, absl::StrCat("assembly ", name)));
    }
    TakeAll();
    for (const auto &[name, global] : module_.globals) {
      bool has = absl::c_any_of(global.addresses, [&](const auto &address) {
        return IsInMember(address.second);
      });
      if (has) stores_.assumed.insert(absl::StrCat("variable ", name));
    }
    while (is_changed_) {
      is_changed_ = false;
      for (const auto &[name, function] : module_.functions) {
        if (!function.blocks.empty()) ReadFunction(function);
      }
    }
    is_noted_ = true;
    for (const auto &[name, function] : module_.functions) {
      if (!Stores(name)) continue;
      found_ = {.function = &function};
      ReadFunction(function);
      sites_.emplace(name, found_);
    }
    for (const auto &[function, uses] : uses_) {
      AddResult(function, uses);
    }
    return std::move(stores_);
  }

 private:
  struct Variable {
    TypeRef type;
    Origins holds = {};  // the addresses in it
  };

  // Finds the functions that can be called through a pointer.
  void TakeAll() {
    for (const auto &[name, function] : module_.functions) {
      for (const Block &block : function.blocks) {
        for (const Instruction &each : block.instructions) Take(each.operands);
      }
    }
    for (const auto &[name, global] : module_.globals) {
      for (const auto &[offset, address] : global.addresses) {
        taken_.insert(address.name);
      }
    }
  }
  // The same of those that are among `values`.
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as values are in values.
  void Take(std::span<const Value> values) {
    for (const Value &value : values) {
      if (value.kind == Value::Kind::kGlobal) taken_.insert(value.name);
      Take(value.elements);
    }
  }
  // Whether the function changes the member, that of its own name or by an
  // address that it is given.
  bool Stores(std::string_view function) const {
    auto found = uses_.find(function);
    return found != uses_.end() &&
           absl::c_any_of(found->second, [](const auto &uses) {
             return !uses.second.stores.empty();
           });
  }
  void AddResult(std::string_view function,
                 const absl::btree_map<Origin, Uses> &uses) {
    if (auto found = uses.find(kMember); found != uses.end()) {
      const Uses &member = found->second;
      if (!member.stores.empty()) {
        stores_.by[function] = ChangesBy(sites_, function, SizeOf(member_));
      }
      stores_.assumed.insert(member.left.begin(), member.left.end());
      if (member.is_renamed) Assume("names ", function);
    }
    if (auto found = uses.find(kBytes); found != uses.end()) {
      if (!found->second.stores.empty() || !found->second.left.empty()) {
        Assume("bytes ", function);
      }
      if (found->second.is_renamed) Assume("names ", function);
    }
  }

  // Whether the member is, or may be, in a `type`.
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as types are in types.
  bool Holds(TypeRef type) {
    for (size_t i = 0; i < type->members.size(); ++i) {
      if (type->kind == Type::Kind::kStruct && Member(type, i) == cell_) {
        return true;
      }
      if (Holds(type->members[i])) return true;
    }
    return false;
  }
  // Whether a struct like `type` may be in `in`.
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as types are in types.
  bool MayBeIn(TypeRef type, TypeRef in) {
    for (TypeRef member : in->members) {
      if (IsByte(member) || MayBeIn(type, member)) return true;
    }
    return in->kind == Type::Kind::kStruct &&
           (MayBeUnion(in) || Member(type, 0) == Member(in, 0));
  }
  std::optional<size_t> Member(TypeRef type, size_t member) {
    return places_.Member(type, member);
  }

  // What a getelementptr says of where it goes.
  struct Step {
    bool is_named = false;      // by a member
    bool is_to_member = false;  // through the one that is asked for
    size_t start = 0;           // how many operands say where that begins
    TypeRef type;               // what is there
  };
  Step StepOf(const Instruction &step) {
    Step result = {.type = Known(step.type)};
    for (size_t i = kFirstIndex + 1; i < step.operands.size(); ++i) {
      size_t member = 0;
      if (result.type->kind == Type::Kind::kStruct) {
        member = step.operands[i].number;
        result.is_named = true;
        if (Member(result.type, member) == cell_) {
          result.is_to_member = true;
          result.start = i + 1;
        }
      }
      result.type = result.type->members[member];
    }
    return result;
  }

  // Whether `address`, of something of the whole program, is that of a part of
  // the member.
  bool IsInMember(const Value &address) {
    auto global = module_.globals.find(address.name);
    return global != module_.globals.end() &&
           Meets(Known(global->second.type), address.number, 1);
  }
  // Whether a part of the member is among `size` bytes, `offset` into a `type`.
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as types are in types.
  bool Meets(TypeRef type, uint64_t offset, uint64_t size) {
    if (type->kind != Type::Kind::kStruct) {
      return !type->members.empty() &&
             MeetsOneOf(type->members[0], offset, size);
    }
    for (size_t i = 0; i < type->members.size(); ++i) {
      uint64_t begin = OffsetOf(type, i);
      uint64_t from = std::max(offset, begin);
      uint64_t to = std::min(offset + size, begin + SizeOf(type->members[i]));
      if (from < to && (Member(type, i) == cell_ ||
                        Meets(type->members[i], from - begin, to - from))) {
        return true;
      }
    }
    return false;
  }
  // The same of an array of `element`.
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as types are in types.
  bool MeetsOneOf(TypeRef element, uint64_t offset, uint64_t size) {
    // Nothing is in an element without a size, wherever it is.
    offset %= std::max<uint64_t>(SizeOf(element), 1);
    return offset + size > SizeOf(element) ? Holds(element)
                                           : Meets(element, offset, size);
  }

  void ReadFunction(const Function &function) {
    function_ = &function;
    registers_.clear();
    variables_.clear();
    variable_of_.clear();
    makers_.clear();
    for (size_t i = 0; i < function.parameters.size(); ++i) {
      registers_[function.parameters[i].name].insert(kFirstParameter + i);
    }
    first_variable_ = kFirstParameter + function.parameters.size();
    is_new_ = true;
    while (is_new_) {
      is_new_ = false;
      for (const Block &block : function.blocks) {
        absl::c_for_each(block.instructions, [&](const Instruction &each) {
          ReadInstruction(each);
        });
      }
    }
  }
  void Insert(Origins &to, const Origins &origins) {
    for (Origin origin : origins) {
      if (to.insert(origin).second) is_new_ = true;
    }
  }
  void Result(const Instruction &instruction, const Origins &origins) {
    if (!origins.empty()) Insert(registers_[instruction.result], origins);
  }
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as values are in values.
  Origins OriginsOf(const Value &value) {
    Origins origins;
    if (value.kind == Value::Kind::kRegister) {
      auto found = registers_.find(value.name);
      if (found != registers_.end()) origins = found->second;
    }
    if (value.kind == Value::Kind::kGlobal) {
      origins.insert(IsInMember(value) ? kMember : kElsewhere);
    }
    if (value.kind == Value::Kind::kNumber && value.number != 0 &&
        Known(value.type)->kind == Type::Kind::kPointer) {
      origins.insert(kBytes);
    }
    for (const Value &element : value.elements) {
      Origins more = OriginsOf(element);
      origins.insert(more.begin(), more.end());
    }
    return origins;
  }
  Origins OriginsOfAll(const std::vector<Value> &values) {
    Origins all;
    for (const Value &value : values) {
      Origins origins = OriginsOf(value);
      all.insert(origins.begin(), origins.end());
    }
    return all;
  }
  Variable *absl_nullable VariableOf(Origin origin) {
    return origin < first_variable_ ? nullptr
                                    : &variables_[origin - first_variable_];
  }
  // The addresses that are in the variables among `origins`.
  Origins HeldIn(const Origins &origins) {
    Origins held;
    for (Origin origin : origins) {
      if (const Variable *variable = VariableOf(origin)) {
        held.insert(variable->holds.begin(), variable->holds.end());
      }
    }
    return held;
  }
  // The same of all that an address may be of. In any other memory may be any
  // address from elsewhere.
  Origins LoadedFrom(const Origins &origins) {
    Origins loaded = HeldIn(origins);
    if (absl::c_any_of(
            origins, [&](Origin origin) { return origin < first_variable_; })) {
      loaded.insert(kElsewhere);
    }
    return loaded;
  }
  // Someone else may store in the variables among `origins`, one of `others` or
  // what is from elsewhere.
  void Open(const Origins &origins, const Origins &others = {}) {
    for (Origin origin : origins) {
      if (Variable *variable = VariableOf(origin)) {
        Insert(variable->holds, others);
        Insert(variable->holds, {kElsewhere});
      }
    }
  }

  void Assume(std::string_view what, std::string_view function) {
    stores_.assumed.insert(absl::StrCat(what, function));
  }
  void Set(bool &is_so) {
    if (!is_so) is_changed_ = true;
    is_so = true;
  }
  void Note(absl::btree_set<std::string> &notes, std::string note) {
    if (notes.insert(std::move(note)).second) is_changed_ = true;
  }
  // For each of `origins` that is not a variable of the function.
  void ForEachUse(const Origins &origins, absl::FunctionRef<void(Uses &)> use) {
    for (Origin origin : origins) {
      if (origin < first_variable_) use(uses_[function_->name][origin]);
    }
  }
  // What is at `origins` changes in `where`, by the operand `operand` of the
  // instruction that is being read.
  void NoteStores(const Origins &origins, const std::string &where,
                  std::optional<size_t> operand) {
    ForEachUse(origins, [&](Uses &uses) { Note(uses.stores, where); });
    if (!is_noted_) return;
    for (Origin origin : origins) {
      if (origin >= first_variable_ || origin == kBytes ||
          origin == kElsewhere) {
        continue;
      }
      std::optional<size_t> parameter;
      if (origin != kMember) parameter = origin - kFirstParameter;
      found_.sites[parameter].emplace(Known(instruction_), operand);
    }
  }
  void NoteRenamed(const Origins &origins) {
    ForEachUse(origins, [&](Uses &uses) { Set(uses.is_renamed); });
  }
  // Addresses go where they are not followed, with what the variables hold that
  // they are those of. It is left to prove that nobody stores there. Gives all
  // that someone may have from there.
  Origins NoteLeft(Origins origins, const std::string &what) {
    size_t known = 0;
    while (known != origins.size()) {
      known = origins.size();
      Origins held = HeldIn(origins);
      origins.insert(held.begin(), held.end());
    }
    ForEachUse(origins, [&](Uses &uses) { Note(uses.left, what); });
    Open(origins, origins);
    origins.insert(kElsewhere);
    return origins;
  }
  std::string AddressHere() const {
    return absl::StrCat("address ", function_->name);
  }

  void ReadInstruction(const Instruction &instruction) {
    instruction_ = &instruction;
    const std::vector<Value> &operands = instruction.operands;
    switch (instruction.code) {
      case Code::kAlloca:
        AddVariable(instruction);
        return;
      case Code::kLoad:
        Result(instruction, LoadedFrom(OriginsOf(operands[0])));
        return;
      case Code::kStore:
        Store(1, operands[0]);
        return;
      case Code::kAtomic:
      case Code::kExchange:
        Result(instruction, LoadedFrom(OriginsOf(operands[0])));
        Store(0, operands.back());
        return;
      case Code::kAddress:
        ReadStep(instruction);
        return;
      case Code::kCall:
        ReadCall(instruction);
        return;
      case Code::kReturn:
        Return(OriginsOfAll(operands));
        return;
      case Code::kCompare:
        return;
      case Code::kSelect:
        Result(instruction, OriginsOf(operands[1]));
        Result(instruction, OriginsOf(operands[2]));
        return;
      case Code::kCast:
        if (instruction.word == "inttoptr") Result(instruction, {kBytes});
        [[fallthrough]];
      case Code::kBinary:
      case Code::kPhi:
      case Code::kFreeze:
      case Code::kExtractValue:
      case Code::kInsertValue:
      case Code::kExtractElement:
      case Code::kInsertElement:
      case Code::kShuffle:
        Result(instruction, OriginsOfAll(operands));
        return;
      // None of these has a result or stores anything.
      case Code::kBranch:
      case Code::kSwitch:
      case Code::kUnreachable:
      case Code::kFence:
        return;
    }
  }
  void Return(Origins origins) {
    ForEachUse(origins, [&](Uses &uses) { Set(uses.is_returned); });
    if (!taken_.contains(function_->name) ||
        !HasAddress(Known(function_->result))) {
      return;
    }
    // Who calls it through a pointer knows only what it was given itself.
    absl::erase_if(origins, [](Origin origin) { return origin >= kElsewhere; });
    NoteLeft(origins, AddressHere());
  }
  void AddVariable(const Instruction &instruction) {
    Origin origin = first_variable_ + variables_.size();
    if (!variable_of_.try_emplace(instruction.result, origin).second) return;
    variables_.push_back({.type = Known(instruction.type)});
    Result(instruction, {origin});
  }
  void ReadStep(const Instruction &instruction) {
    const Value &base = instruction.operands[0];
    Step step = StepOf(instruction);
    makers_.insert_or_assign(instruction.result, step);
    Origins origins = OriginsOf(base);
    bool is_in_variable =
        !origins.empty() && absl::c_all_of(origins, [&](Origin origin) {
          const Variable *variable = VariableOf(origin);
          return variable != nullptr && !Holds(variable->type);
        });
    bool is_in_member =
        !step.is_named || MayBeIn(Known(instruction.type), member_);
    if (!is_in_member) {
      NoteRenamed(origins);
      if (absl::erase_if(origins, [&](Origin origin) {
            return origin < first_variable_;
          }) != 0) {
        origins.insert(kElsewhere);
      }
    }
    if (step.is_to_member) {
      origins.insert(kMember);
      AddStart(instruction, step.start);
    }
    bool is_there = absl::c_all_of(
        std::span(instruction.operands).subspan(kFirstIndex), IsZero);
    if (IsByte(Known(instruction.type)) && !is_there && !is_in_variable) {
      origins.insert(kBytes);
    }
    Result(instruction, origins);
  }

  void AddStart(const Instruction &step, size_t operands) {
    if (!is_noted_) return;
    found_.starts.push_back(step);
    found_.starts.back().operands.resize(operands);
  }

  // `value` is stored at the operand `where` of the instruction.
  void Store(size_t where, const Value &value) {
    const Value &address = Known(instruction_)->operands[where];
    Origins to = OriginsOf(address);
    NoteStores(to, function_->name, where);
    TypeRef type = Known(value.type);
    // A number goes to what has its type there, and who has that address got it
    // by a name. It may be more than what is named.
    Change(address, SizeOf(type), IsScalar(type) && !IsNamed(address), "copy ");
    Keep(to, OriginsOf(value));
  }
  bool IsNamed(const Value &address) const {
    if (address.kind == Value::Kind::kGlobal) return true;
    auto maker = makers_.find(address.name);
    return maker != makers_.end() && maker->second.is_named;
  }
  // `size` bytes at `address` change, or nobody knows how many. If it is not
  // known what is there, that is left to prove as `what`, unless it `is_fine`.
  void Change(const Value &address, std::optional<uint64_t> size, bool is_fine,
              std::string_view what) {
    std::optional<bool> meets = MeetsAt(address, size);
    if (!size.has_value() && meets == false) meets.reset();
    NoteChange(meets, is_fine, what);
  }
  void NoteChange(std::optional<bool> meets, bool is_fine,
                  std::string_view what) {
    if (meets == true) NoteStores({kMember}, function_->name, std::nullopt);
    if (!meets.has_value() && !is_fine) Assume(what, function_->name);
  }
  // `values` are stored at `to`.
  void Keep(const Origins &to, const Origins &values) {
    bool is_followed = !to.empty();
    for (Origin origin : to) {
      Variable *variable = VariableOf(origin);
      if (variable == nullptr) {
        is_followed = false;
      } else {
        Insert(variable->holds, values);
      }
    }
    if (!is_followed) NoteLeft(values, AddressHere());
  }
  // Whether the member may be among the `size` bytes at `address`, or in all
  // that is named there, by what is known to be there. None if nothing is.
  std::optional<bool> MeetsAt(const Value &address,
                              std::optional<uint64_t> size) {
    auto maker = makers_.find(address.name);
    if (address.kind == Value::Kind::kRegister && maker != makers_.end() &&
        maker->second.is_named) {
      const Step &step = maker->second;
      if (size.value_or(0) > SizeOf(step.type)) return std::nullopt;
      return step.is_to_member || Holds(step.type);
    }
    auto global = module_.globals.find(address.name);
    if (address.kind == Value::Kind::kGlobal &&
        global != module_.globals.end()) {
      TypeRef type = Known(global->second.type);
      uint64_t left = SizeOf(type) - std::min(address.number, SizeOf(type));
      if (left == 0 || size.value_or(left) > left) return std::nullopt;
      return Meets(type, address.number, size.value_or(left));
    }
    return MeetsVariable(OriginsOf(address));
  }
  // The same of the variables among `origins`: it is not there if it is in none
  // of them, and they are all.
  std::optional<bool> MeetsVariable(const Origins &origins) {
    bool is_known = !origins.empty();
    for (Origin origin : origins) {
      const Variable *variable = VariableOf(origin);
      if (variable == nullptr) {
        is_known = false;
      } else if (Holds(variable->type)) {
        return true;
      }
    }
    return is_known ? std::optional(false) : std::nullopt;
  }

  // Whether `call` fills memory or copies to it. Then it is read.
  bool ReadMemoryCall(const Instruction &call) {
    // A register may have the name of one of them.
    if (call.callee.kind != Value::Kind::kGlobal) return false;
    const std::string &name = call.callee.name;
    bool is_copy = IsCopy(name) || IsCopyOfC(name);
    bool is_fill = IsFill(name);
    if (!is_copy && !is_fill) return false;
    const std::vector<Value> &operands = call.operands;
    Origins to = OriginsOf(operands[0]);
    NoteStores(to, function_->name, 0);
    std::optional<uint64_t> size;
    if (operands[2].kind == Value::Kind::kNumber) size = operands[2].number;
    Change(operands[0], size, false, is_copy ? "copy " : "clear ");
    Result(call, to);
    if (is_copy) Keep(to, LoadedFrom(OriginsOf(operands[1])));
    return true;
  }
  void ReadCall(const Instruction &call) {
    const std::string &name = call.callee.name;
    if (ReadMemoryCall(call)) return;
    if (KeepsNothing(name)) {
      // It fills the variable with where the other arguments are.
      if (name.starts_with("llvm.va_")) Open(OriginsOfAll(call.operands));
      return;
    }
    if (GivesBack(name)) {
      Result(call, OriginsOf(call.operands[0]));
      return;
    }
    if (call.callee.kind == Value::Kind::kAssembly) {
      ReadAssembly(call);
      return;
    }
    auto found = module_.functions.find(name);
    bool is_named = call.callee.kind == Value::Kind::kGlobal;
    if (is_named && found != module_.functions.end() &&
        !found->second.blocks.empty()) {
      ReadKnownCall(call, found->second);
      return;
    }
    std::string what =
        is_named ? absl::StrCat("outside ", name) : AddressHere();
    ResultOfOther(call, NoteLeft(OriginsOfAll(call.operands), what));
    for (const Value &operand : call.operands) {
      if (MeetsAt(operand, {}) == true) {
        stores_.assumed.insert(what);
      }
    }
  }
  // `call` may give back one of `origins`. A number is none of them: who makes
  // an address of it has a line for that.
  void ResultOfOther(const Instruction &call, const Origins &origins) {
    if (HasAddress(Known(call.type))) Result(call, origins);
  }
  void ReadAssembly(const Instruction &call) {
    stores_.assumed.insert("assembly");
    for (size_t i = 0; i < call.operands.size(); ++i) {
      const Value &operand = call.operands[i];
      Origins origins = OriginsOf(operand);
      if (IsPromised(operand, "elementtype(")) {
        Open(origins);
        Result(call, LoadedFrom(origins));
        NoteStores(origins, function_->name, i);
        bool is_struct = IsPromised(operand, "elementtype(%") ||
                         IsPromised(operand, "elementtype({");
        NoteChange(MeetsAt(operand, {}), !is_struct, "copy ");
      } else {
        ResultOfOther(call, NoteLeft(origins, AddressHere()));
      }
    }
    ResultOfOther(call, {kElsewhere});
  }
  // What a function of the program does with an argument of `call`.
  void ReadArgument(const Instruction &call, size_t i) {
    const Value &operand = call.operands[i];
    Origins origins = OriginsOf(operand);
    // The function has a copy, which is made here.
    if (IsPromised(operand, "byval")) {
      NoteChange(MeetsAt(operand, {}), false, "copy ");
    }
    // A copy, as what follows may move it.
    Uses there = uses_[call.callee.name][kFirstParameter + i];
    for (const std::string &where : there.stores) {
      NoteStores(origins, where, i);
    }
    for (const std::string &what : there.left) NoteLeft(origins, what);
    if (there.is_returned) Result(call, origins);
    if (there.is_renamed) NoteRenamed(origins);
    // What a variable holds is not followed into the function.
    NoteLeft(HeldIn(origins), AddressHere());
    Open(origins);
  }
  void ReadKnownCall(const Instruction &call, const Function &callee) {
    for (size_t i = 0; i < call.operands.size(); ++i) {
      if (i < callee.parameters.size()) {
        ReadArgument(call, i);
      } else {
        NoteLeft(OriginsOf(call.operands[i]), AddressHere());
      }
    }
    for (Origin origin : {kMember, kBytes, kElsewhere}) {
      if (uses_[callee.name][origin].is_returned) Result(call, {origin});
    }
  }

  const Module &module_;
  Places places_;
  std::optional<size_t> cell_;  // of `places_`, which alone has these numbers
  TypeRef member_;
  MemberStores stores_;
  absl::btree_set<std::string_view> taken_;  // what has its address somewhere
  // By function.
  absl::btree_map<std::string, absl::btree_map<Origin, Uses>> uses_;
  bool is_changed_ = true;  // something in `uses_`
  // What changes the member, by function. It is noted when `uses_` is known.
  bool is_noted_ = false;
  absl::btree_map<std::string, FunctionStores> sites_;
  // Of the function that is being read.
  FunctionStores found_;  // if `is_noted_`
  const Instruction *absl_nullable instruction_ = nullptr;
  const Function *absl_nullable function_ = nullptr;
  absl::flat_hash_map<std::string_view, Origins> registers_;
  absl::flat_hash_map<std::string_view, Step> makers_;
  absl::flat_hash_map<std::string_view, Origin> variable_of_;
  std::vector<Variable> variables_;
  Origin first_variable_ = kFirstParameter;
  bool is_new_ = true;  // something in `registers_` or `variables_`
};

}  // namespace

absl::StatusOr<MemberStores> StoresOf(const Module &module,
                                      std::string_view type, size_t member) {
  auto found = module.structs.find(type);
  if (found == module.structs.end() ||
      member >= found->second->members.size()) {
    return NotFoundErrorBuilder() << "no member " << member << " of " << type;
  }
  if (!module.unread.empty()) {
    const auto &[name, why] = *module.unread.begin();
    return FailedPreconditionErrorBuilder()
           << "not read: " << name << ": " << why;
  }
  Reader reader(module, found->second, member);
  if (reader.IsUnknown()) {
    return NotFoundErrorBuilder() << "only a base: " << type;
  }
  return reader.Read();
}

}  // namespace bedrock
