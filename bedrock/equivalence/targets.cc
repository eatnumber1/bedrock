// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/targets.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "bedrock/equivalence/intrinsics.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/places.h"
#include "bedrock/equivalence/virtual_functions.h"

namespace bedrock {
namespace {

// source: x86-64, arm64 and every other machine of ours.
constexpr int kAddressBits = 64;
// source: the same.
constexpr uint64_t kAddressBytes = 8;

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as types are in types.
bool HoldsAddress(TypeRef type) {
  if (type->kind == Type::Kind::kPointer) return true;
  if (type->kind == Type::Kind::kInteger) return type->bits >= kAddressBits;
  return absl::c_any_of(type->members, HoldsAddress);
}

// Where addresses may be in a `type` that is `offset` bytes into something:
// each from the first number to before the second one.
using Ranges = std::vector<std::pair<uint64_t, uint64_t>>;
// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as types are in types.
void AddAddresses(TypeRef type, uint64_t offset, Ranges &ranges) {
  if (!HoldsAddress(type)) return;
  if (type->members.empty()) {
    ranges.emplace_back(offset, offset + SizeOf(type));
  } else if (type->kind == Type::Kind::kStruct) {
    for (size_t i = 0; i < type->members.size(); ++i) {
      AddAddresses(type->members[i], offset + OffsetOf(type, i), ranges);
    }
  } else {
    uint64_t size = SizeOf(type->members[0]);
    for (uint64_t i = 0; i < type->count; ++i) {
      AddAddresses(type->members[0], offset + (i * size), ranges);
    }
  }
}

// Those of the parts of a `type` at `address` that may have an address. A part
// goes on to the next one.
std::vector<Part> AddressParts(FunctionPlaces &places, const Value &address,
                               TypeRef type) {
  Ranges ranges;
  AddAddresses(type, 0, ranges);
  std::vector<Part> parts = places.PartsAt(address, SizeOf(type));
  std::vector<Part> found;
  for (const Part &part : parts) {
    auto next = absl::c_find_if(
        parts, [&](const Part &other) { return other.offset > part.offset; });
    uint64_t end = next == parts.end() ? SizeOf(type) : next->offset;
    if (absl::c_any_of(ranges, [&](const auto &range) {
          return range.first < end && part.offset < range.second;
        })) {
      found.push_back(part);
    }
  }
  return found;
}

bool IsPromised(const std::vector<std::string> &promises,
                std::string_view what) {
  return absl::c_any_of(promises, [&](const std::string &promise) {
    return promise.starts_with(what);
  });
}

// Whether `function` takes the arguments of `call`.
bool Takes(const Function &function, const Instruction &call) {
  if (call.operands.size() < function.parameters.size()) return false;
  for (size_t i = 0; i < function.parameters.size(); ++i) {
    const Value &given = call.operands[i];
    const Value &taken = function.parameters[i];
    TypeRef given_type = Known(given.type);
    TypeRef taken_type = Known(taken.type);
    // Nothing here says how a struct or a vector is given.
    if (IsScalar(given_type) && IsScalar(taken_type) &&
        !ArePassedAlike(given_type, taken_type)) {
      return false;
    }
    for (std::string_view what : {"sret", "byval"}) {
      if (IsPromised(given.promises, what) !=
          IsPromised(taken.promises, what)) {
        return false;
      }
    }
  }
  return true;
}

// A type of clang that what `access` loads or stores has, by the rule of C that
// an object is used by its own type. None if it may be any: clang says nothing
// of an atomic one, and calls a member of a union a char. It has one name for
// the address of a function and a `void *`.
std::string_view OwnType(const Instruction &access) {
  if (access.lies_there == nullptr) return {};
  std::string_view type = *access.lies_there;
  return type == "omnipotent char" ? std::string_view() : type;
}

// Whether `type` may be the address of a function.
bool MayBeFunction(std::string_view type) {
  return type.empty() || type.starts_with("any ");
}

// Whether `type` is the address of an object that has a type, such as "p1 int".
bool IsPointer(std::string_view type) {
  type = type.substr(0, 2);
  return type >= "p1" && type <= "p9";
}

// Small numbers.
class Numbers {
 public:
  void Insert(size_t number) {
    size_t word = number / kBits;
    words_.resize(std::max(words_.size(), word + 1));
    words_[word] |= uint64_t{1} << (number % kBits);
  }
  bool Has(size_t number) const {
    size_t word = number / kBits;
    return word < words_.size() &&
           ((words_[word] >> (number % kBits)) & 1) != 0;
  }
  bool IsEmpty() const { return words_.empty(); }
  // Adds `others`, and returns those that it had not.
  Numbers Add(const Numbers &others) {
    Numbers added;
    words_.resize(std::max(words_.size(), others.words_.size()));
    for (size_t i = 0; i < others.words_.size(); ++i) {
      uint64_t more = others.words_[i] & ~words_[i];
      if (more == 0) continue;
      added.words_.resize(i + 1);
      added.words_[i] = more;
      words_[i] |= more;
    }
    return added;
  }

 private:
  // source: uint64_t.
  static constexpr size_t kBits = 64;
  std::vector<uint64_t> words_;
};

class Flow {
 public:
  Flow(const Module &module, bool is_whole)
      : module_(module),
        is_whole_(is_whole && module.unread.empty()),
        places_(module) {
    if (is_whole_) virtual_ = VirtualFunctionsIn(module);
    if (!virtual_.empty()) targets_.assumed.insert("tables");
    Add(unnamed_, kUnnamed);
    Edge(typed_, unnamed_);
    Edge(pointers_, typed_);
    for (const auto &[name, function] : module.functions) {
      result_of_.emplace(&function, New());
      for (size_t i = 0; i < function.parameters.size(); ++i) New();
    }
    AddGlobals();
    assemblies_.insert(module.assembly);
    for (const auto &[name, function] : module.functions) {
      AddFunction(function);
    }
    for (const auto &[name, function] : module.functions) {
      bool is_followed = is_whole_ && called_.contains(&function) &&
                         !items_.contains(&function);
      if (!is_followed) {
        AddUnknownCaller(function);
      } else if (!function.is_internal || IsInAssembly(name)) {
        named_.emplace_back(absl::StrCat("callers ", name),
                            ParametersOf(function));
      }
    }
    AddNamedVariables();
  }

  ProgramTargets Follow() {
    while (!open_.empty()) {
      Node node = open_.back();
      open_.pop_back();
      Numbers fresh = std::exchange(nodes_[node].fresh, {});
      for (Node to : nodes_[node].to) Add(to, fresh);
    }
    AssumeNobodyNames();
    // The cell is open, and nobody said what someone outside stores there.
    if (absl::c_any_of(by_name_, [&](Node node) {
          return nodes_[node].items.Has(kUnnamed) && !IsUnknown(node);
        })) {
      targets_.assumed.insert("library objects");
    }
    targets_.assumed.merge(OnlyDefinitions(module_));
    for (const Call &call : calls_) {
      targets_.calls[call.instruction] = TargetsOf(call);
    }
    for (const auto &[function, stored] : stored_) {
      if (!nodes_[stored].items.IsEmpty()) Assume("address ", function->name);
    }
    if (!nodes_[typed_].items.IsEmpty()) targets_.assumed.insert("types");
    if (!nodes_[pointers_].items.IsEmpty()) {
      targets_.assumed.insert("pointer types");
    }
    return std::move(targets_);
  }

 private:
  // Something that has a value: a register, a cell, or what a function gives
  // back.
  using Node = size_t;
  // What may come to a node: a function with its address taken, or one of
  // these.
  using Item = size_t;
  // An address from a place that nothing names.
  static constexpr Item kUnnamed = 0;
  // One of a function outside of the program.
  static constexpr Item kOutside = 1;
  // One of those in a variable whose type has no name.
  static constexpr Item kInTable = 2;
  static constexpr Item kFirstFunction = kInTable + 1;

  struct NodeData {
    std::vector<Node> to = {};
    Numbers items = {};
    Numbers fresh = {};  // those of `items` that `to` has not yet
  };
  struct Call {
    const Function *absl_nonnull from;
    const Instruction *absl_nonnull instruction;
    Node callee;
  };

  Node New() {
    nodes_.emplace_back();
    return nodes_.size() - 1;
  }
  Node CellNode(size_t cell) {
    auto [found, is_new] = cells_.try_emplace(cell, 0);
    if (is_new) found->second = New();
    return found->second;
  }
  Node Register(std::string_view name) {
    auto [found, is_new] = registers_.try_emplace(name, 0);
    if (is_new) found->second = New();
    return found->second;
  }
  // What is stored as a `type` at places that nothing names.
  Node StoredAs(std::string_view type) {
    auto [found, is_new] = stored_as_.try_emplace(type, 0);
    if (is_new) {
      found->second = New();
      Edge(found->second, IsPointer(type) ? pointers_ : typed_);
    }
    return found->second;
  }
  Node ParameterOf(const Function &function, size_t i) const {
    return result_of_.at(&function) + 1 + i;
  }
  // Where comes what a caller gives. What is more than the parameters is in
  // memory.
  std::vector<Node> ParametersOf(const Function &function) const {
    std::vector<Node> nodes;
    nodes.reserve(function.parameters.size());
    for (size_t i = 0; i < function.parameters.size(); ++i) {
      nodes.push_back(ParameterOf(function, i));
    }
    if (function.is_variadic) nodes.push_back(unnamed_);
    return nodes;
  }
  Item ItemOf(const Function &function) {
    auto [found, is_new] =
        items_.try_emplace(&function, kFirstFunction + functions_.size());
    if (is_new) functions_.push_back(&function);
    return found->second;
  }
  const Function &FunctionOf(Item item) const {
    return *functions_[item - kFirstFunction];
  }

  void Add(Node node, const Numbers &items) {
    NodeData &data = nodes_[node];
    Numbers added = data.items.Add(items);
    if (added.IsEmpty()) return;
    if (data.fresh.IsEmpty()) open_.push_back(node);
    data.fresh.Add(added);
  }
  void Add(Node node, Item item) {
    Numbers one;
    one.Insert(item);
    Add(node, one);
  }
  void Edge(Node from, Node to) {
    nodes_[from].to.push_back(to);
    Add(to, nodes_[from].items);
  }

  void Assume(std::string_view what, std::string_view function) {
    targets_.assumed.insert(absl::StrCat(what, function));
  }

  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as values are in values.
  void Carry(const Value &value, Node to) {
    if (!HoldsAddress(Known(value.type))) return;
    if (value.kind == Value::Kind::kRegister) Edge(Register(value.name), to);
    for (const Value &element : value.elements) Carry(element, to);
    if (value.kind != Value::Kind::kGlobal) return;
    auto function = module_.functions.find(value.name);
    if (function != module_.functions.end()) Add(to, ItemOf(function->second));
  }
  // The address `value` goes where no name does: that of a member, a variable
  // or a function.
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as values are in values.
  void Open(FunctionPlaces &places, const Value &value) {
    for (const Value &element : value.elements) Open(places, element);
    if (value.kind == Value::Kind::kGlobal) {
      auto function = module_.functions.find(value.name);
      if (function != module_.functions.end()) ItemOf(function->second);
    }
    for (size_t cell : places.ScalarsAt(value)) {
      Edge(CellNode(cell), unnamed_);
      Edge(unnamed_, CellNode(cell));
    }
  }

  void AddGlobals() {
    Function none;
    FunctionPlaces places(places_, none);
    for (const auto &[name, global] : module_.globals) {
      AddGlobal(places, global);
    }
  }
  static Value PlaceOf(const Global &global) {
    return {
        .kind = Value::Kind::kGlobal, .type = global.type, .name = global.name};
  }
  void AddGlobal(FunctionPlaces &places, const Global &global) {
    Value place = PlaceOf(global);
    if (!global.is_defined) {
      GiveMemory(places, place);
      if (HasUnnamed(places, global)) Add(unnamed_, kOutside);
    }
    // An object has only its address, so no load names it: virtual_functions.h.
    bool is_virtual = IsVirtualTable(global.name);
    for (const auto &[offset, address] : global.addresses) {
      Open(places, address);
      auto function = module_.functions.find(address.name);
      if (function == module_.functions.end() || is_virtual) continue;
      place.number = offset;
      AddToTable(places.PartsAt(place, kAddressBytes),
                 ItemOf(function->second));
    }
  }
  // Whether an address may be somewhere in it that has no cell, or its length
  // is not known.
  static bool HasUnnamed(FunctionPlaces &places, const Global &global) {
    TypeRef type = Known(global.type);
    return SizeOf(type) == 0 ||
           absl::c_any_of(
               AddressParts(places, PlaceOf(global), type),
               [](const Part &part) { return !part.cell.has_value(); });
  }
  void AddToTable(const std::vector<Part> &parts, Item item) {
    for (const Part &part : parts) {
      if (part.cell.has_value()) {
        Add(CellNode(*part.cell), item);
      } else {
        in_tables_.insert(item);
      }
    }
  }
  void AddFunction(const Function &function) {
    stored_.emplace_back(&function, New());
    Edge(stored_.back().second, unnamed_);
    registers_.clear();
    variables_.clear();
    for (size_t i = 0; i < function.parameters.size(); ++i) {
      registers_.emplace(function.parameters[i].name, ParameterOf(function, i));
    }
    FunctionPlaces places(places_, function);
    for (const Block &block : function.blocks) {
      for (const Instruction &instruction : block.instructions) {
        AddInstruction(places, instruction);
      }
    }
  }
  void AddInstruction(FunctionPlaces &places, const Instruction &instruction) {
    const std::vector<Value> &operands = instruction.operands;
    Code code = instruction.code;
    if (code == Code::kAlloca) {
      variables_.emplace(instruction.result, Known(instruction.type));
      return;
    }
    if (code == Code::kLoad) {
      AddLoad(places, instruction);
      return;
    }
    if (code == Code::kStore) {
      Open(places, operands[0]);
      std::string_view type = OwnType(instruction);
      Store(places, operands[1], operands[0],
            MayBeFunction(type) ? stored_.back().second : StoredAs(type));
      return;
    }
    if (code == Code::kAtomic || code == Code::kExchange) {
      Open(places, operands.back());
      Load(places, operands[0], Known(operands.back().type),
           Register(instruction.result));
      LoadStoredAs({}, Register(instruction.result));
      Store(places, operands[0], operands.back(), stored_.back().second);
      return;
    }
    if (code == Code::kAddress) {
      Carry(operands[0], Register(instruction.result));
      return;
    }
    if (code == Code::kCall) {
      AddCall(places, instruction);
      return;
    }
    if (code == Code::kCompare) return;
    Node to = code == Code::kReturn ? result_of_.at(stored_.back().first)
                                    : Register(instruction.result);
    for (const Value &operand : operands) {
      Open(places, operand);
      Carry(operand, to);
    }
  }
  void AddLoad(FunctionPlaces &places, const Instruction &load) {
    Node to = Register(load.result);
    auto functions = virtual_.find(&load);
    if (functions != virtual_.end()) {
      AddVirtual(functions->second, to);
      return;
    }
    const Value &address = load.operands[0];
    Load(places, address, Known(load.type), to);
    if (!IsOnlyByName(address)) LoadStoredAs(OwnType(load), to);
  }
  void AddVirtual(const VirtualFunctions &functions, Node to) {
    for (std::string_view name : functions.functions) {
      Add(to, ItemOf(module_.functions.find(name)->second));
    }
    if (functions.is_any) AddUnknown(to);
  }
  void Load(FunctionPlaces &places, const Value &address, TypeRef type,
            Node to) {
    if (!HoldsAddress(type)) return;
    bool is_variable = address.kind == Value::Kind::kRegister &&
                       variables_.contains(address.name);
    if (!is_variable) {
      Add(to, kInTable);
      if (!is_whole_) AddUnknown(to);
    }
    if (IsOnlyByName(address) || IsGlobalByName(address)) {
      by_name_.push_back(to);
    } else {
      targets_.assumed.insert("library objects");
    }
    for (const Part &part : AddressParts(places, address, type)) {
      Edge(part.cell.has_value() ? CellNode(*part.cell) : unnamed_, to);
    }
  }
  // Whether `address` is that of a variable of the program that has a cell of
  // its own, or that nobody changes. Who stores there by another name has
  // opened the cell.
  bool IsGlobalByName(const Value &address) const {
    if (address.kind != Value::Kind::kGlobal) return false;
    auto global = module_.globals.find(address.name);
    return global != module_.globals.end() && global->second.is_defined &&
           (global->second.is_constant || IsScalar(Known(global->second.type)));
  }
  // Whether `address` is a variable of the function that is being read, with a
  // cell of its own, which a struct has not. Who stores there by another name
  // has opened the cell.
  bool IsOnlyByName(const Value &address) const {
    if (address.kind != Value::Kind::kRegister) return false;
    auto variable = variables_.find(address.name);
    return variable != variables_.end() && IsScalar(variable->second);
  }
  // What a store of the same type may have put there, where nothing names it.
  void LoadStoredAs(std::string_view type, Node to) {
    if (type.empty()) {
      Edge(typed_, to);
    } else if (!MayBeFunction(type)) {
      Edge(StoredAs(type), to);
    }
  }
  // It comes to `unnamed` where nothing names the address.
  void Store(FunctionPlaces &places, const Value &address, const Value &value,
             Node unnamed) {
    TypeRef type = Known(value.type);
    if (!HoldsAddress(type)) return;
    for (const Part &part : AddressParts(places, address, type)) {
      Carry(value, part.cell.has_value() ? CellNode(*part.cell) : unnamed);
    }
  }
  const std::string &Reading() const { return stored_.back().first->name; }
  void AddCall(FunctionPlaces &places, const Instruction &call) {
    const std::string &name = call.callee.name;
    if (KeepsNothing(name)) return;
    for (const Value &operand : call.operands) Open(places, operand);
    auto function = module_.functions.find(name);
    // A register may have the name of a function.
    bool is_read = call.callee.kind == Value::Kind::kGlobal &&
                   function != module_.functions.end() &&
                   !function->second.blocks.empty();
    if (is_read) {
      AddArguments(call, function->second);
      return;
    }
    if (call.callee.kind == Value::Kind::kAssembly) assemblies_.insert(name);
    AddUnknown(Register(call.result));
    // One outside of the program may store there, and so may LLVM.
    for (const Value &operand : call.operands) GiveMemory(places, operand);
    if (call.callee.kind == Value::Kind::kRegister) {
      calls_.push_back({.from = stored_.back().first,
                        .instruction = &call,
                        .callee = Register(name)});
    } else if (IsCopy(name)) {
      AddCopy(places, call);
    } else if (GivesMemory(call)) {
      bool is_named = call.callee.kind == Value::Kind::kGlobal;
      Assume(is_named ? "outside " : "assembly ", is_named ? name : Reading());
    }
  }
  void AddArguments(const Instruction &call, const Function &function) {
    called_.insert(&function);
    Edge(result_of_.at(&function), Register(call.result));
    // What is more than the parameters is read from memory that nothing names.
    for (size_t i = 0; i < call.operands.size(); ++i) {
      bool is_parameter = i < function.parameters.size();
      Carry(call.operands[i],
            is_parameter ? ParameterOf(function, i) : stored_.back().second);
    }
  }
  void AddUnknownCaller(const Function &function) {
    for (Node node : ParametersOf(function)) AddUnknown(node);
  }
  // Whether it changes nothing if what nobody knows comes to `node`.
  bool IsUnknown(Node node) const {
    const Numbers &items = nodes_[node].items;
    return items.Has(kUnnamed) && items.Has(kOutside);
  }
  // The nodes that matter to what is said of a call, or to where an address of
  // a function is stored: something unknown there would change it.
  absl::flat_hash_set<Node> NodesThatMatter() const {
    absl::flat_hash_map<Node, std::vector<Node>> from;
    for (Node node = 0; node < nodes_.size(); ++node) {
      for (Node to : nodes_[node].to) from[to].push_back(node);
    }
    absl::flat_hash_set<Node> matters;
    std::vector<Node> open;
    auto add = [&](Node node) {
      if (!IsUnknown(node) && matters.insert(node).second) open.push_back(node);
    };
    for (const Call &call : calls_) add(call.callee);
    for (const auto &[function, stored] : stored_) {
      if (nodes_[stored].items.IsEmpty()) add(stored);
    }
    while (!open.empty()) {
      Node node = open.back();
      open.pop_back();
      absl::c_for_each(from[node], add);
    }
    return matters;
  }
  // Names what someone outside of the program may give something by its name.
  void AssumeNobodyNames() {
    absl::flat_hash_set<Node> matters = NodesThatMatter();
    for (const auto &[name, nodes] : named_) {
      if (absl::c_any_of(nodes,
                         [&](Node node) { return matters.contains(node); })) {
        targets_.assumed.insert(name);
      }
    }
  }
  // Whether an assembly may name it: other words with that in them count, too.
  bool IsInAssembly(std::string_view name) const {
    return absl::c_any_of(assemblies_, [&](std::string_view text) {
      return absl::StrContains(text, name);
    });
  }
  void AddNamedVariables() {
    Function none;
    FunctionPlaces places(places_, none);
    for (const auto &[name, global] : module_.globals) {
      bool is_named = !global.is_internal || IsInAssembly(name);
      if (!global.is_defined || global.is_constant || !is_named) continue;
      std::vector<Node> nodes;
      for (size_t cell : places.CellsFrom(PlaceOf(global))) {
        nodes.push_back(CellNode(cell));
      }
      if (HasUnnamed(places, global)) nodes.push_back(unnamed_);
      named_.emplace_back(absl::StrCat("variable ", name), std::move(nodes));
    }
  }
  void AddCopy(FunctionPlaces &places, const Instruction &call) {
    auto from = module_.globals.find(call.operands[1].name);
    bool is_without_address = call.operands[1].kind == Value::Kind::kGlobal &&
                              from != module_.globals.end() &&
                              from->second.is_constant &&
                              from->second.addresses.empty();
    bool is_told = !places.CellsFrom(call.operands[0]).empty();
    if (!is_told && !is_without_address) Assume("copy ", Reading());
  }
  // Whether who is called may store in memory of the program.
  bool GivesMemory(const Instruction &call) const {
    return absl::c_any_of(call.operands, [&](const Value &operand) {
      auto global = module_.globals.find(operand.name);
      bool is_variable = operand.kind == Value::Kind::kGlobal &&
                         global != module_.globals.end() &&
                         !global->second.is_constant;
      bool is_computed = operand.kind == Value::Kind::kRegister &&
                         Known(operand.type)->kind == Type::Kind::kPointer;
      return is_variable || is_computed;
    });
  }
  void GiveMemory(FunctionPlaces &places, const Value &address) {
    for (size_t cell : places.CellsFrom(address)) AddUnknown(CellNode(cell));
  }
  void AddUnknown(Node node) {
    Edge(unnamed_, node);
    Add(node, kOutside);
  }
  // Those that `items` stand for.
  std::vector<Item> Functions(const Numbers &items) const {
    std::vector<Item> all;
    for (size_t i = 0; i < functions_.size(); ++i) {
      Item item = kFirstFunction + i;
      if (items.Has(kUnnamed) || items.Has(item) ||
          (items.Has(kInTable) && in_tables_.contains(item))) {
        all.push_back(item);
      }
    }
    return all;
  }
  CallTargets TargetsOf(const Call &call) {
    const Numbers &items = nodes_[call.callee].items;
    CallTargets targets = {.is_by_signature = items.Has(kUnnamed),
                           .is_outside = items.Has(kOutside)};
    if (targets.is_outside && GivesMemory(*call.instruction)) {
      Assume("pointer ", call.from->name);
    }
    for (Item item : Functions(items)) {
      const Function &function = FunctionOf(item);
      if (Takes(function, *call.instruction)) {
        targets.functions.insert(function.name);
        continue;
      }
      Assume("arguments ", call.from->name);
      if (items.Has(item)) targets.unlike.insert(function.name);
    }
    return targets;
  }

  const Module &module_;
  bool is_whole_;
  Places places_;
  absl::flat_hash_map<const Instruction *absl_nonnull, VirtualFunctions>
      virtual_;
  std::vector<NodeData> nodes_;
  std::vector<Node> open_;  // those with something fresh
  Node unnamed_ = New();    // what is at places that nothing names
  Node typed_ = New();      // what is stored there as no address of a function
  Node pointers_ = New();   // the same, as that of something else
  absl::flat_hash_map<std::string_view, Node> stored_as_;  // by the type
  // The nodes of the parameters are behind it.
  absl::flat_hash_map<const Function *absl_nonnull, Node> result_of_;
  absl::flat_hash_set<const Function *absl_nonnull> called_;  // by their names
  // What someone outside of the program can name, as `assumed` has it, and
  // where comes what they may give it.
  std::vector<std::pair<std::string, std::vector<Node>>> named_;
  absl::btree_set<std::string_view> assemblies_;
  absl::flat_hash_map<size_t, Node> cells_;
  // Of the function that is being read.
  absl::flat_hash_map<std::string_view, Node> registers_;
  absl::flat_hash_map<std::string_view, TypeRef> variables_;
  // Those with their address taken.
  std::vector<const Function *absl_nonnull> functions_;
  absl::flat_hash_map<const Function *absl_nonnull, Item> items_;
  absl::flat_hash_set<Item> in_tables_;
  std::vector<Call> calls_;    // those through a pointer
  std::vector<Node> by_name_;  // what is loaded from a variable by its name
  // What a function stores at places that nothing names. The last one is the
  // one that is being read.
  std::vector<std::pair<const Function *absl_nonnull, Node>> stored_;
  ProgramTargets targets_;
};

}  // namespace

ProgramTargets TargetsIn(const Module &module, bool is_whole) {
  return Flow(module, is_whole).Follow();
}

}  // namespace bedrock
