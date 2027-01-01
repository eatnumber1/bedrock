// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/targets.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/places.h"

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

// What LLVM says to itself, or asks, of an address.
bool KeepsNothing(std::string_view intrinsic) {
  constexpr auto kNames = std::to_array<std::string_view>(
      {"llvm.lifetime.", "llvm.memset.", "llvm.assume", "llvm.prefetch.",
       "llvm.invariant.", "llvm.is.constant.", "llvm.va_", "llvm.objectsize."});
  return absl::c_any_of(kNames, [&](std::string_view name) {
    return intrinsic.starts_with(name);
  });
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
    Add(unnamed_, kUnnamed);
    AddGlobals();
    for (const auto &[name, function] : module.functions) {
      AddFunction(function);
    }
  }

  absl::flat_hash_map<const Instruction *absl_nonnull, CallTargets> Follow() {
    while (!open_.empty()) {
      Node node = open_.back();
      open_.pop_back();
      Numbers fresh = std::exchange(nodes_[node].fresh, {});
      for (Node to : nodes_[node].to) Add(to, fresh);
    }
    absl::flat_hash_map<const Instruction *absl_nonnull, CallTargets> calls;
    for (const auto &[call, callee] : calls_) {
      calls[call] = TargetsOf(nodes_[callee].items, *call);
    }
    return calls;
  }

 private:
  // Something that has a value: a register or a cell.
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
  void AddGlobal(FunctionPlaces &places, const Global &global) {
    Value place = {
        .kind = Value::Kind::kGlobal, .type = global.type, .name = global.name};
    if (!global.is_defined) GiveMemory(places, place);
    // source: Itanium C++ ABI, 5.1.4: tables of virtual functions. What is
    // loaded from one is not known, as an object has only its address.
    bool is_virtual =
        global.name.starts_with("_ZTV") || global.name.starts_with("_ZTC");
    for (const auto &[offset, address] : global.addresses) {
      Open(places, address);
      auto function = module_.functions.find(address.name);
      if (function == module_.functions.end() || is_virtual) continue;
      place.number = offset;
      AddToTable(places.PartsAt(place, kAddressBytes),
                 ItemOf(function->second));
    }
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
    registers_.clear();
    variables_.clear();
    for (const Value &parameter : function.parameters) {
      AddUnknown(Register(parameter.name));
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
      variables_.insert(instruction.result);
      return;
    }
    if (code == Code::kLoad) {
      Load(places, operands[0], Known(instruction.type),
           Register(instruction.result));
      return;
    }
    if (code == Code::kStore) {
      Open(places, operands[0]);
      Store(places, operands[1], operands[0]);
      return;
    }
    if (code == Code::kAtomic || code == Code::kExchange) {
      Open(places, operands.back());
      Load(places, operands[0], Known(operands.back().type),
           Register(instruction.result));
      Store(places, operands[0], operands.back());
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
    Node to = Register(instruction.result);
    for (const Value &operand : operands) {
      Open(places, operand);
      Carry(operand, to);
    }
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
    for (const Part &part : places.PartsAt(address, SizeOf(type))) {
      Edge(part.cell.has_value() ? CellNode(*part.cell) : unnamed_, to);
    }
  }
  void Store(FunctionPlaces &places, const Value &address, const Value &value) {
    TypeRef type = Known(value.type);
    if (!HoldsAddress(type)) return;
    for (const Part &part : places.PartsAt(address, SizeOf(type))) {
      Carry(value, part.cell.has_value() ? CellNode(*part.cell) : unnamed_);
    }
  }
  void AddCall(FunctionPlaces &places, const Instruction &call) {
    const std::string &name = call.callee.name;
    if (KeepsNothing(name)) return;
    for (const Value &operand : call.operands) Open(places, operand);
    AddUnknown(Register(call.result));
    if (call.callee.kind == Value::Kind::kRegister) {
      calls_.emplace_back(&call, Register(name));
    }
    auto function = module_.functions.find(name);
    bool is_read =
        function != module_.functions.end() && !function->second.blocks.empty();
    if (is_read) return;
    // One outside of the program may store there, and so may LLVM.
    for (const Value &operand : call.operands) GiveMemory(places, operand);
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
  CallTargets TargetsOf(const Numbers &items, const Instruction &call) const {
    CallTargets targets = {.is_by_signature = items.Has(kUnnamed),
                           .is_outside = items.Has(kOutside)};
    for (Item item : Functions(items)) {
      const Function &function = FunctionOf(item);
      if (Takes(function, call)) {
        targets.functions.insert(function.name);
      } else if (items.Has(item)) {
        targets.unlike.insert(function.name);
      }
    }
    return targets;
  }

  const Module &module_;
  bool is_whole_;
  Places places_;
  std::vector<NodeData> nodes_;
  std::vector<Node> open_;  // those with something fresh
  Node unnamed_ = New();    // what is at places that nothing names
  absl::flat_hash_map<size_t, Node> cells_;
  // Of the function that is being read.
  absl::flat_hash_map<std::string_view, Node> registers_;
  absl::flat_hash_set<std::string_view> variables_;
  // Those with their address taken.
  std::vector<const Function *absl_nonnull> functions_;
  absl::flat_hash_map<const Function *absl_nonnull, Item> items_;
  absl::flat_hash_set<Item> in_tables_;
  // Those through a pointer, and that.
  std::vector<std::pair<const Instruction *absl_nonnull, Node>> calls_;
};

}  // namespace

absl::flat_hash_map<const Instruction *absl_nonnull, CallTargets> TargetsIn(
    const Module &module, bool is_whole) {
  return Flow(module, is_whole).Follow();
}

}  // namespace bedrock
