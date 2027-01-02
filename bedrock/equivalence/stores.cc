// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/stores.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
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
#include "absl/container/flat_hash_set.h"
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

// source: LLVM's datalayout of x86-64: an address has 64 bits.
constexpr int kPointerBits = 64;

// Where an address is from, as a function sees it: one of these, a parameter,
// or a variable of the function.
using Origin = size_t;
constexpr Origin kMember = 0;  // the function names the member
constexpr Origin kBytes = 1;   // it is made from bytes or a number
// It is made from a number at which there is no object, by who asks.
constexpr Origin kImage = 2;
// It is from memory, from a call that is not followed, or of something else
// that has a name. So it may be any but that of a variable of the function.
constexpr Origin kElsewhere = 3;
// Of a number alone: how far the copy of a CPU is from what it is a copy of.
constexpr Origin kDistance = 4;
constexpr Origin kFirstParameter = kDistance + 1;
using Origins = absl::btree_set<Origin>;

// What a function and those that it calls do with an address.
struct Uses {
  absl::btree_set<std::string> stores = {};  // the functions that store there
  absl::btree_set<std::string> loads = {};   // the ones that load from there
  absl::btree_set<std::string> left = {};    // what to prove, as it goes on
  bool is_returned = false;
  bool is_returned_as_number = false;
  // It is taken for that of something else: a struct that may not be there.
  bool is_renamed = false;
};

bool IsByte(TypeRef type) {
  return type->kind == Type::Kind::kInteger && type->bits == kByte;
}

// Whether a number of `type` can be a whole address.
bool IsNumber(TypeRef type) {
  return type->kind == Type::Kind::kInteger && type->bits == kPointerBits;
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
  Reader(const Module &module, TypeRef type, size_t member,
         std::span<const AddressRange> no_objects,
         std::span<const std::string> distances)
      : module_(module),
        no_objects_(no_objects),
        distances_(distances.begin(), distances.end()),
        are_followed_(!no_objects.empty() || !distances.empty()),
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
    is_at_start_ = absl::c_any_of(module_.structs, [&](const auto &type) {
      return Meets(Known(type.second), 0, 1);
    });
    ReadAll();
    is_noted_ = true;
    for (const auto &[name, function] : module_.functions) {
      if (!Stores(function)) continue;
      found_ = {.function = &function};
      ReadFunction(function);
      sites_.emplace(name, found_);
    }
    for (const auto &[name, function] : module_.functions) {
      auto uses = uses_.find(&function);
      if (uses != uses_.end()) AddResult(name, uses->second);
      auto assumed = assumed_by_.find(&function);
      if (assumed != assumed_by_.end()) AddAssumed(assumed->second);
    }
    for (const auto &[name, global] : module_.globals) {
      bool has = absl::c_any_of(global.addresses, [&](const auto &address) {
        return IsInMember(address.second);
      });
      if (has) NoteWholeLeft(absl::StrCat("variable ", name));
    }
    AddAssumed(assumed_);
    return std::move(stores_);
  }

 private:
  // What is left to prove, as MemberStores has it.
  struct Assumed {
    absl::btree_set<std::string> always = {};
    absl::btree_set<std::string> left = {};
    absl::btree_set<std::string> of_reads = {};
  };
  struct Variable {
    TypeRef type;
    Origins holds = {};    // the addresses in it
    Origins numbers = {};  // the same as NumbersOf has it, if it is one number
    bool is_open = false;  // someone else may have its address
  };

  // Reads each function, and again when what it calls turned out to do more.
  void ReadAll() {
    absl::flat_hash_map<const Function *absl_nonnull,
                        std::vector<const Function *absl_nonnull>>
        callers;
    for (const auto &[name, function] : module_.functions) {
      AddCallees(function);
      for (const Function *absl_nonnull callee : CalleesOf(function)) {
        callers[callee].push_back(&function);
      }
    }
    std::vector<const Function *absl_nonnull> order = CalleesFirst();
    std::deque<const Function *absl_nonnull> open(order.begin(), order.end());
    absl::flat_hash_set<const Function *absl_nonnull> is_open(open.begin(),
                                                              open.end());
    while (!open.empty()) {
      const Function &function = *open.front();
      open.pop_front();
      is_open.erase(&function);
      is_changed_ = false;
      ReadFunction(function);
      if (!is_changed_) continue;
      for (const Function *absl_nonnull caller : callers[&function]) {
        if (is_open.insert(caller).second) open.push_back(caller);
      }
    }
  }
  // All functions that have code, each behind those that it calls, but where
  // they call each other. So most of them are read once.
  std::vector<const Function *absl_nonnull> CalleesFirst() const {
    std::vector<const Function *absl_nonnull> order;
    absl::flat_hash_set<const Function *absl_nonnull> seen;
    // Those that are still to do, and whether what they call is done.
    std::vector<std::pair<const Function *absl_nonnull, bool>> open;
    for (const auto &[name, function] : module_.functions) {
      if (!function.blocks.empty()) open.emplace_back(&function, false);
    }
    while (!open.empty()) {
      auto [function, is_ready] = open.back();
      open.pop_back();
      if (is_ready) {
        order.push_back(function);
      } else if (seen.insert(function).second) {
        open.emplace_back(function, true);
        for (const Function *absl_nonnull callee : CalleesOf(*function)) {
          open.emplace_back(callee, false);
        }
      }
    }
    return order;
  }
  void AddCallees(const Function &function) {
    for (const Block &block : function.blocks) {
      for (const Instruction &each : block.instructions) {
        const Function *absl_nullable callee = FindCallee(each);
        if (callee != nullptr) callees_.emplace(&each, callee);
      }
    }
  }
  std::vector<const Function *absl_nonnull> CalleesOf(
      const Function &function) const {
    std::vector<const Function *absl_nonnull> callees;
    for (const Block &block : function.blocks) {
      for (const Instruction &each : block.instructions) {
        auto callee = callees_.find(&each);
        if (callee != callees_.end()) callees.push_back(callee->second);
      }
    }
    return callees;
  }

  // The function of the program that is called by its name, if it is one.
  const Function *absl_nullable FindCallee(const Instruction &call) const {
    if (call.code != Code::kCall || call.callee.kind != Value::Kind::kGlobal) {
      return nullptr;
    }
    auto found = module_.functions.find(call.callee.name);
    return found == module_.functions.end() || found->second.blocks.empty()
               ? nullptr
               : &found->second;
  }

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
  bool Stores(const Function &function) const {
    auto found = uses_.find(&function);
    return found != uses_.end() &&
           absl::c_any_of(found->second, [](const auto &uses) {
             return !uses.second.stores.empty();
           });
  }
  void AddAssumed(const Assumed &assumed) {
    stores_.assumed.insert(assumed.always.begin(), assumed.always.end());
    stores_.left.insert(assumed.left.begin(), assumed.left.end());
    stores_.assumed_of_reads.insert(assumed.of_reads.begin(),
                                    assumed.of_reads.end());
  }
  void AddResult(std::string_view function,
                 const absl::btree_map<Origin, Uses> &uses) {
    if (auto found = uses.find(kMember); found != uses.end()) {
      const Uses &member = found->second;
      if (!member.stores.empty()) {
        stores_.by[function] = ChangesBy(sites_, function, SizeOf(member_));
      }
      if (!member.loads.empty()) stores_.reads[function] = member.loads;
      for (const std::string &what : member.left) NoteWholeLeft(what);
      if (member.is_renamed) Assume("names ", function);
    }
    if (auto found = uses.find(kBytes); found != uses.end()) {
      AddResultOfBytes(function, found->second);
    }
    if (auto found = uses.find(kImage); found != uses.end()) {
      AddResultOfImage(function, found->second);
    }
  }
  void AddResultOfImage(std::string_view function, const Uses &image) {
    if (!image.stores.empty() || !image.left.empty() || image.is_renamed) {
      Assume("image ", function);
    }
    if (!image.loads.empty()) AssumeOfReads("image ", function);
  }
  void AddResultOfBytes(std::string_view function, const Uses &bytes) {
    if (!bytes.stores.empty() || !bytes.left.empty()) {
      Assume("bytes ", function);
    }
    if (!bytes.loads.empty()) AssumeOfReads("bytes ", function);
    if (bytes.is_renamed) Assume("names ", function);
  }

  // Whether the member is, or may be, in a `type`.
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as types are in types.
  bool Holds(TypeRef type) {
    auto known = holds_.find(type);
    if (known != holds_.end()) return known->second;
    bool holds = false;
    for (size_t i = 0; i < type->members.size() && !holds; ++i) {
      holds = (type->kind == Type::Kind::kStruct && IsCell(type, i)) ||
              Holds(type->members[i]);
    }
    holds_.emplace(type, holds);
    return holds;
  }
  // Whether a struct like `type` may be in the member.
  bool MayBeInMember(TypeRef type) {
    auto known = may_be_in_.find(type);
    if (known != may_be_in_.end()) return known->second;
    bool may_be = MayBeIn(type, member_);
    may_be_in_.emplace(type, may_be);
    return may_be;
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
  // Whether it is the one that is asked for.
  bool IsCell(TypeRef type, size_t member) {
    auto [known, is_new] = is_cell_.try_emplace({type, member}, false);
    if (is_new) known->second = Member(type, member) == cell_;
    return known->second;
  }

  // What a getelementptr says of where it goes.
  struct Step {
    bool is_named = false;       // by a member
    bool is_to_member = false;   // through the one that is asked for
    size_t start = 0;            // how many operands say where that begins
    TypeRef type;                // what is there
    std::string_view base = {};  // the variable of the program, if it is one
  };
  Step StepOf(const Instruction &step) {
    Step result = {.type = Known(step.type)};
    const Value &base = step.operands[0];
    if (base.kind == Value::Kind::kGlobal) result.base = base.name;
    for (size_t i = kFirstIndex + 1; i < step.operands.size(); ++i) {
      size_t member = 0;
      if (result.type->kind == Type::Kind::kStruct) {
        member = step.operands[i].number;
        result.is_named = true;
        if (IsCell(result.type, member)) {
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
      if (from < to && (IsCell(type, i) ||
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
    numbers_.clear();
    for (size_t i = 0; i < function.parameters.size(); ++i) {
      const Value &parameter = function.parameters[i];
      registers_[parameter.name].insert(kFirstParameter + i);
      if (IsNumber(Known(parameter.type))) {
        numbers_[parameter.name] = NumbersGiven(function, i);
      }
    }
    first_variable_ = NumberOrigin(function, function.parameters.size());
    is_new_ = true;
    while (is_new_) {
      is_new_ = false;
      // Of an address nothing is known before all that makes it is read.
      assumed_ = {};
      for (const Block &block : function.blocks) {
        last_stores_.clear();
        absl::c_for_each(block.instructions, [&](const Instruction &each) {
          ReadInstruction(each);
          KeepLastStore(each);
        });
      }
    }
    assumed_by_[&function] = std::exchange(assumed_, {});
  }
  // What a variable of one number has is what was stored there last, if nothing
  // else may have changed it since.
  void KeepLastStore(const Instruction &each) {
    if (each.code == Code::kCall || each.code == Code::kAtomic ||
        each.code == Code::kExchange) {
      last_stores_.clear();
    }
    if (each.code != Code::kStore) return;
    auto variable = variable_of_.find(each.operands[1].name);
    if (each.operands[1].kind != Value::Kind::kRegister ||
        variable == variable_of_.end()) {
      last_stores_.clear();
      return;
    }
    last_stores_.erase(each.operands[1].name);
    TypeRef type = Known(each.operands[0].type);
    if (IsOneNumber(*VariableOf(variable->second)) &&
        (IsNumber(type) || type->kind == Type::Kind::kPointer)) {
      last_stores_.emplace(each.operands[1].name, &each.operands.front());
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
    if (value.kind == Value::Kind::kNumber &&
        Known(value.type)->kind == Type::Kind::kPointer) {
      origins = NumbersFrom(value.number, value.number);
    }
    for (const Value &element : value.elements) {
      Origins more = OriginsOf(element);
      origins.insert(more.begin(), more.end());
    }
    return origins;
  }
  // The origin of an address that a function makes of its parameter `i`, a
  // number.
  static Origin NumberOrigin(const Function &function, size_t i) {
    return kFirstParameter + function.parameters.size() + i;
  }
  // What NumbersOf has for a parameter of `function`.
  Origins NumbersGiven(const Function &function, size_t i) const {
    Origins numbers;
    if (are_followed_) numbers.insert(NumberOrigin(function, i));
    // Not all who call it are known.
    if (!are_followed_ || !function.is_internal ||
        taken_.contains(function.name)) {
      numbers.insert(kBytes);
    }
    return numbers;
  }
  // The origins of an address that is any of the numbers from `low` to `high`,
  // which goes around if `high` is less.
  Origins NumbersFrom(uint64_t low, uint64_t high) const {
    if (low == 0 && high == 0) return {};
    Origin origin = IsWithoutObjects(low, high) ? kImage : kBytes;
    return {origin};
  }
  bool IsWithoutObjects(uint64_t low, uint64_t high) const {
    // Each range goes on where another has ended, so none is needed twice.
    for (size_t i = 0; i < no_objects_.size(); ++i) {
      auto range = absl::c_find_if(no_objects_, [&](const AddressRange &each) {
        return each.low <= low && low <= each.high;
      });
      if (range == no_objects_.end()) return false;
      if (high - low <= range->high - low) return true;
      low = range->high + 1;
    }
    return false;
  }
  // The origins that the number `value` has, if it is taken for an address.
  // None is known to be one until it is known of all that make it.
  Origins NumbersOf(const Value &value) {
    TypeRef type = Known(value.type);
    if (type->kind == Type::Kind::kPointer) return OriginsOf(value);
    if (!IsNumber(type)) return {kBytes};
    if (value.kind == Value::Kind::kGlobal) return OriginsOf(value);
    if (value.kind == Value::Kind::kNumber) {
      return NumbersFrom(value.number, value.number);
    }
    if (value.kind != Value::Kind::kRegister) return {kBytes};
    auto found = numbers_.find(value.name);
    return found == numbers_.end() ? Origins() : found->second;
  }
  // The same of the number that `instruction` gives.
  Origins NumbersBy(const Instruction &instruction) {
    const std::vector<Value> &operands = instruction.operands;
    if (instruction.code == Code::kFreeze) return NumbersOf(operands[0]);
    if (instruction.code == Code::kCast && instruction.word == "ptrtoint") {
      return NumbersOf(operands[0]);
    }
    if (!are_followed_) return {kBytes};
    if (instruction.code == Code::kPhi) return NumbersOfAll(operands);
    if (instruction.code == Code::kSelect) {
      return NumbersOfAll(std::span(operands).subspan(1));
    }
    if (instruction.code == Code::kLoad) return NumbersAt(operands[0]);
    if (instruction.code == Code::kBinary && instruction.word == "add") {
      return NumbersOfSum(NumbersOf(operands[0]), NumbersOf(operands[1]));
    }
    if (instruction.code == Code::kCast) return NumbersOfCast(instruction);
    if (instruction.code == Code::kCall) return NumbersOfCall(instruction);
    return {kBytes};
  }
  Origins NumbersOfAll(std::span<const Value> values) {
    Origins numbers;
    for (const Value &value : values) Add(numbers, NumbersOf(value));
    return numbers;
  }
  static void Add(Origins &to, const Origins &more) {
    to.insert(more.begin(), more.end());
  }
  // Of a number that is one of `some` and one of `others` together.
  Origins NumbersOfSum(const Origins &some, const Origins &others) {
    // None has 0 in it: where nothing is in one, the sum may be the other.
    if ((some.empty() && HasMoreThanDistance(others)) ||
        (others.empty() && HasMoreThanDistance(some))) {
      return {kBytes};
    }
    Origins numbers;
    bool has_copy = some.empty() != others.empty();  // of null
    for (Origin one : some) {
      for (Origin other : others) {
        Origin sum = SumOf(one, other);
        numbers.insert(sum);
        has_copy |= sum != kBytes;
      }
    }
    if (has_copy) assumed_.always.insert("copies");
    return numbers;
  }
  static Origin SumOf(Origin one, Origin other) {
    if (one == kDistance) std::swap(one, other);
    // Two distances lead to no copy, and an error has none.
    bool is_copy = other == kDistance && one != kDistance && one != kImage;
    return is_copy ? one : kBytes;
  }
  static bool HasMoreThanDistance(const Origins &numbers) {
    return absl::c_any_of(numbers,
                          [](Origin origin) { return origin != kDistance; });
  }
  // Of the number that lies at `address`.
  Origins NumbersAt(const Value &address) {
    if (IsDistance(address)) return {kDistance};
    Origins origins = OriginsOf(address);
    auto last = last_stores_.find(address.name);
    if (address.kind == Value::Kind::kRegister && last != last_stores_.end() &&
        !VariableOf(*origins.begin())->is_open) {
      return NumbersOf(*last->second);
    }
    return NumbersIn(origins);
  }
  // Whether it is the address of a variable of `distances_`, or of a part.
  bool IsDistance(const Value &address) const {
    if (address.kind == Value::Kind::kGlobal) {
      return distances_.contains(address.name);
    }
    auto maker = makers_.find(address.name);
    return address.kind == Value::Kind::kRegister && maker != makers_.end() &&
           distances_.contains(maker->second.base);
  }
  // The origins of the address that is made of the number `value`.
  Origins AddressesOf(const Value &value) {
    Origins addresses = NumbersOf(value);
    if (addresses.erase(kDistance) != 0) addresses.insert(kBytes);
    return addresses;
  }
  // Of the number that assembly gives: what it loads from a variable.
  Origins NumbersOfAssembly(const Instruction &call) {
    if (call.operands.size() != 1) return {kBytes};
    const Value &operand = call.operands[0];
    if (IsDistance(operand)) return {kDistance};
    auto global = module_.globals.find(operand.name);
    bool is_address = operand.kind == Value::Kind::kGlobal &&
                      global != module_.globals.end() &&
                      Known(global->second.type)->kind == Type::Kind::kPointer;
    Origin origin = is_address ? kElsewhere : kBytes;
    return {origin};
  }
  // Of the number that lies at one of `origins`.
  Origins NumbersIn(const Origins &origins) {
    Origins numbers;
    for (Origin origin : origins) {
      const Variable *variable = VariableOf(origin);
      bool is_one = variable != nullptr && IsOneNumber(*variable);
      Add(numbers, is_one ? variable->numbers : Origins({kBytes}));
    }
    return origins.empty() ? Origins({kBytes}) : numbers;
  }
  // Whether all that is loaded or stored there at once is one number.
  static bool IsOneNumber(const Variable &variable) {
    return IsNumber(variable.type) ||
           variable.type->kind == Type::Kind::kPointer;
  }
  Origins NumbersOfCast(const Instruction &cast) {
    bool has_sign = cast.word == "sext";
    int bits = Known(cast.operands[0].type)->bits;
    if ((!has_sign && cast.word != "zext") || bits >= kPointerBits) {
      return {kBytes};
    }
    uint64_t end = uint64_t{1} << bits;
    return has_sign ? NumbersFrom(-(end / 2), (end / 2) - 1)
                    : NumbersFrom(0, end - 1);
  }
  Origins NumbersOfCall(const Instruction &call) {
    if (GivesBack(call.callee.name)) return NumbersOf(call.operands[0]);
    if (call.callee.kind == Value::Kind::kAssembly) {
      return NumbersOfAssembly(call);
    }
    auto known = callees_.find(&call);
    if (known == callees_.end() || !IsNumber(Known(known->second->result))) {
      return {kBytes};
    }
    const Function &callee = *known->second;
    Origins numbers;
    for (Origin origin : {kMember, kBytes, kImage, kElsewhere, kDistance}) {
      if (IsReturnedAsNumber(callee, origin)) numbers.insert(origin);
    }
    for (size_t i = 0; i < callee.parameters.size(); ++i) {
      Add(numbers, NumbersOfArgument(call, callee, i));
    }
    return numbers;
  }
  // Of the number that `callee` gives back, if it is from its parameter `i`.
  Origins NumbersOfArgument(const Instruction &call, const Function &callee,
                            size_t i) {
    bool is_address = IsReturnedAsNumber(callee, kFirstParameter + i);
    bool is_number = IsReturnedAsNumber(callee, NumberOrigin(callee, i));
    if (!is_address && !is_number) return {};
    // What is not given may be anything.
    if (i >= call.operands.size()) return {kBytes};
    Origins numbers;
    if (is_address) numbers = OriginsOf(call.operands[i]);
    if (is_number) Add(numbers, NumbersOf(call.operands[i]));
    return numbers;
  }
  bool IsReturnedAsNumber(const Function &function, Origin origin) {
    return uses_[&function][origin].is_returned_as_number;
  }
  // `numbers` are stored in what the variables among `origins` are.
  void KeepNumbers(const Origins &origins, const Origins &numbers) {
    for (Origin origin : origins) {
      if (Variable *variable = VariableOf(origin)) {
        Insert(variable->numbers, numbers);
      }
    }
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
        is_new_ |= !variable->is_open;
        variable->is_open = true;
      }
    }
    KeepNumbers(origins, {kBytes});
  }

  void Assume(std::string_view what, std::string_view function) {
    assumed_.always.insert(absl::StrCat(what, function));
  }
  void AssumeOfReads(std::string_view what, std::string_view function) {
    assumed_.of_reads.insert(absl::StrCat(what, function));
  }
  // The address of the member goes on as `what` says.
  void NoteWholeLeft(const std::string &what) {
    assumed_.always.insert(what);
    assumed_.left.insert(what);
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
      if (origin < first_variable_) use(uses_[function_][origin]);
    }
  }
  // What is at `origins` changes in `where`, by the operand `operand` of the
  // instruction that is being read.
  void NoteStores(const Origins &origins, const std::string &where,
                  std::optional<size_t> operand) {
    ForEachUse(origins, [&](Uses &uses) { Note(uses.stores, where); });
    if (!is_noted_) return;
    for (Origin origin : origins) {
      if (origin >= first_variable_ || origin == kBytes || origin == kImage ||
          origin == kElsewhere) {
        continue;
      }
      std::optional<size_t> parameter;
      if (origin != kMember) {
        parameter = (origin - kFirstParameter) % function_->parameters.size();
      }
      found_.sites[parameter].emplace(Known(instruction_), operand);
    }
  }
  void NoteLoads(const Origins &origins, const std::string &where) {
    ForEachUse(origins, [&](Uses &uses) { Note(uses.loads, where); });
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
    if (!instruction.result.empty() && IsNumber(Known(instruction.type))) {
      Origins numbers = NumbersBy(instruction);
      Insert(numbers_[instruction.result], numbers);
    }
    switch (instruction.code) {
      case Code::kAlloca:
        AddVariable(instruction);
        return;
      case Code::kLoad:
        Load(operands[0], Known(instruction.type));
        Result(instruction, LoadedFrom(OriginsOf(operands[0])));
        return;
      case Code::kStore:
        Store(1, operands[0]);
        KeepNumbers(OriginsOf(operands[1]), NumbersOf(operands[0]));
        return;
      case Code::kAtomic:
      case Code::kExchange:
        Load(operands[0], Known(operands.back().type));
        Result(instruction, LoadedFrom(OriginsOf(operands[0])));
        Store(0, operands.back());
        KeepNumbers(OriginsOf(operands[0]), {kBytes});
        return;
      case Code::kAddress:
        ReadStep(instruction);
        return;
      case Code::kCall:
        ReadCall(instruction);
        return;
      case Code::kReturn:
        ReturnNumber(operands);
        Return(OriginsOfAll(operands));
        return;
      case Code::kCompare:
        return;
      case Code::kFreeze:
        Result(instruction, OriginsOfAll(operands));
        return;
      case Code::kSelect:
        Result(instruction, OriginsOf(operands[1]));
        Result(instruction, OriginsOf(operands[2]));
        return;
      case Code::kCast:
        ReadCast(instruction);
        return;
      case Code::kBinary:
      case Code::kPhi:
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
  void ReadCast(const Instruction &cast) {
    const Value &from = cast.operands[0];
    if (cast.word == "inttoptr") Result(cast, AddressesOf(from));
    Result(cast, OriginsOf(from));
  }
  void ReturnNumber(const std::vector<Value> &values) {
    if (values.empty() || !IsNumber(Known(values[0].type))) return;
    ForEachUse(NumbersOf(values[0]),
               [&](Uses &uses) { Set(uses.is_returned_as_number); });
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
        !step.is_named || MayBeInMember(Known(instruction.type));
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
      bool is_start = IsToStart(instruction);
      if (is_start) assumed_.always.insert("starts");
      origins.insert(is_start ? kElsewhere : kBytes);
    }
    Result(instruction, origins);
  }
  // Whether `step`, over bytes, can't come to the member if it comes to the
  // start of a struct that it was in, as container_of of Linux does.
  bool IsToStart(const Instruction &step) const {
    if (is_at_start_) return false;
    const Value &index = step.operands[kFirstIndex];
    if (index.kind != Value::Kind::kNumber ||
        static_cast<int64_t>(index.number) >= 0) {
      return false;
    }
    // In the member may be a struct, which is no larger.
    return IsScalar(member_) || -index.number > SizeOf(member_);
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
  void Load(const Value &address, TypeRef type) {
    NoteLoads(OriginsOf(address), function_->name);
    // The same.
    NoteRead(MeetsSome(address, SizeOf(type)),
             IsScalar(type) && !IsNamed(address));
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
    NoteChange(MeetsSome(address, size), is_fine, what);
  }
  // MeetsAt, of so many bytes or of a number that nobody knows.
  std::optional<bool> MeetsSome(const Value &address,
                                std::optional<uint64_t> size) {
    std::optional<bool> meets = MeetsAt(address, size);
    if (!size.has_value() && meets == false) meets.reset();
    return meets;
  }
  void NoteChange(std::optional<bool> meets, bool is_fine,
                  std::string_view what) {
    if (meets == true) NoteStores({kMember}, function_->name, std::nullopt);
    if (!meets.has_value() && !is_fine) Assume(what, function_->name);
  }
  // As NoteChange, of what is read.
  void NoteRead(std::optional<bool> meets, bool is_fine) {
    if (meets == true) NoteLoads({kMember}, function_->name);
    if (!meets.has_value() && !is_fine) AssumeOfReads("copy ", function_->name);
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
    KeepNumbers(to, {kBytes});
    Result(call, to);
    if (is_copy) {
      NoteLoads(OriginsOf(operands[1]), function_->name);
      NoteRead(MeetsSome(operands[1], size), false);
      Keep(to, LoadedFrom(OriginsOf(operands[1])));
    }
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
    auto callee = callees_.find(&call);
    if (callee != callees_.end()) {
      ReadKnownCall(call, *callee->second);
      return;
    }
    bool is_named = call.callee.kind == Value::Kind::kGlobal;
    std::string what =
        is_named ? absl::StrCat("outside ", name) : AddressHere();
    ResultOfOther(call, NoteLeft(OriginsOfAll(call.operands), what));
    for (const Value &operand : call.operands) {
      if (MeetsAt(operand, {}) == true) NoteWholeLeft(what);
    }
  }
  // `call` may give back one of `origins`. A number is none of them: who makes
  // an address of it has a line for that.
  void ResultOfOther(const Instruction &call, const Origins &origins) {
    if (HasAddress(Known(call.type))) Result(call, origins);
  }
  void ReadAssembly(const Instruction &call) {
    assumed_.always.insert("assembly");
    for (size_t i = 0; i < call.operands.size(); ++i) {
      const Value &operand = call.operands[i];
      Origins origins = OriginsOf(operand);
      if (IsPromised(operand, "elementtype(")) {
        Open(origins);
        Result(call, LoadedFrom(origins));
        NoteStores(origins, function_->name, i);
        NoteLoads(origins, function_->name);
        bool is_struct = IsPromised(operand, "elementtype(%") ||
                         IsPromised(operand, "elementtype({");
        NoteChange(MeetsAt(operand, {}), !is_struct, "copy ");
        NoteRead(MeetsAt(operand, {}), !is_struct);
      } else {
        ResultOfOther(call, NoteLeft(origins, AddressHere()));
      }
    }
    ResultOfOther(call, {kElsewhere});
  }
  // What `callee` does with what it takes for `origin`, which is one of
  // `origins` in the argument `i` of `call`.
  void Pass(const Instruction &call, const Function &callee, size_t i,
            Origin origin, const Origins &origins) {
    // A copy, as what follows may move it.
    Uses there = uses_[&callee][origin];
    for (const std::string &where : there.stores) {
      NoteStores(origins, where, i);
    }
    for (const std::string &where : there.loads) NoteLoads(origins, where);
    for (const std::string &what : there.left) NoteLeft(origins, what);
    if (there.is_returned) Result(call, origins);
    if (there.is_renamed) NoteRenamed(origins);
  }
  // What a function of the program does with an argument of `call`.
  void ReadArgument(const Instruction &call, const Function &callee, size_t i) {
    const Value &operand = call.operands[i];
    Origins origins = OriginsOf(operand);
    // The function has a copy, which is made here.
    if (IsPromised(operand, "byval")) {
      NoteChange(MeetsAt(operand, {}), false, "copy ");
      NoteRead(MeetsAt(operand, {}), false);
    }
    Pass(call, callee, i, kFirstParameter + i, origins);
    if (are_followed_ && IsNumber(Known(callee.parameters[i].type))) {
      Pass(call, callee, i, NumberOrigin(callee, i), AddressesOf(operand));
    }
    // What a variable holds is not followed into the function.
    NoteLeft(HeldIn(origins), AddressHere());
    Open(origins);
  }
  void ReadKnownCall(const Instruction &call, const Function &callee) {
    for (size_t i = 0; i < call.operands.size(); ++i) {
      if (i < callee.parameters.size()) {
        ReadArgument(call, callee, i);
      } else {
        NoteLeft(OriginsOf(call.operands[i]), AddressHere());
      }
    }
    // What is not given may be anything.
    for (size_t i = call.operands.size(); i < callee.parameters.size(); ++i) {
      Pass(call, callee, i, kFirstParameter + i, {kBytes});
      Pass(call, callee, i, NumberOrigin(callee, i), {kBytes});
    }
    for (Origin origin : {kMember, kBytes, kImage, kElsewhere}) {
      if (uses_[&callee][origin].is_returned) Result(call, {origin});
    }
  }

  const Module &module_;
  std::span<const AddressRange> no_objects_;
  absl::flat_hash_set<std::string_view> distances_;
  bool are_followed_;  // numbers
  Places places_;
  std::optional<size_t> cell_;  // of `places_`, which alone has these numbers
  TypeRef member_;
  bool is_at_start_ = false;  // of a struct
  // What is known of types.
  absl::flat_hash_map<std::pair<TypeRef, size_t>, bool> is_cell_;
  absl::flat_hash_map<TypeRef, bool> holds_;
  absl::flat_hash_map<TypeRef, bool> may_be_in_;
  MemberStores stores_;
  absl::btree_set<std::string_view> taken_;  // what has its address somewhere
  // What is called by its name, if the program has it.
  absl::flat_hash_map<const Instruction *absl_nonnull,
                      const Function *absl_nonnull>
      callees_;
  // By function.
  absl::flat_hash_map<const Function *absl_nonnull,
                      absl::btree_map<Origin, Uses>>
      uses_;
  absl::flat_hash_map<const Function *absl_nonnull, Assumed> assumed_by_;
  bool is_changed_ = true;  // something in `uses_`
  // What changes the member, by function. It is noted when `uses_` is known.
  bool is_noted_ = false;
  absl::btree_map<std::string, FunctionStores> sites_;
  // Of the function that is being read.
  FunctionStores found_;  // if `is_noted_`
  const Instruction *absl_nullable instruction_ = nullptr;
  const Function *absl_nullable function_ = nullptr;
  Assumed assumed_;
  absl::flat_hash_map<std::string_view, Origins> registers_;
  absl::flat_hash_map<std::string_view, Step> makers_;
  absl::flat_hash_map<std::string_view, Origins> numbers_;  // see NumbersOf
  absl::flat_hash_map<std::string_view, Origin> variable_of_;
  // By variable, in the block that is being read.
  absl::flat_hash_map<std::string_view, const Value *absl_nonnull> last_stores_;
  std::vector<Variable> variables_;
  Origin first_variable_ = kFirstParameter;
  bool is_new_ = true;  // something in `registers_` or `variables_`
};

}  // namespace

absl::StatusOr<MemberStores> StoresOf(const Module &module,
                                      std::string_view type, size_t member,
                                      std::span<const AddressRange> no_objects,
                                      std::span<const std::string> distances) {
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
  Reader reader(module, found->second, member, no_objects, distances);
  if (reader.IsUnknown()) {
    return NotFoundErrorBuilder() << "only a base: " << type;
  }
  return reader.Read();
}

}  // namespace bedrock
