// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/virtual_functions.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "bedrock/equivalence/ir.h"

namespace bedrock {
namespace {

// source: x86-64, arm64 and every other machine of ours.
constexpr uint64_t kAddressBytes = 8;
// source: the same.
constexpr int kAddressBits = 64;

// Whether clang says that what `access` loads or stores is the address of the
// table that an object has. source: clang's CodeGenTBAA::getVTablePtrType.
bool IsOfTable(const Instruction &access) {
  return access.lies_there != nullptr && *access.lies_there == "vtable pointer";
}

class Tables {
 public:
  explicit Tables(const Module &module) : module_(module) {
    for (const auto &[name, global] : module.globals) {
      for (const auto &[offset, address] : global.addresses) Note(address);
    }
    for (const auto &[name, function] : module.functions) {
      for (const Block &block : function.blocks) {
        for (const Instruction &each : block.instructions) NoteAll(each);
      }
    }
  }

  // What lies `bytes` behind where an object may have its table, or any
  // function if that is not known. A table is entered behind what it has of the
  // whole object.
  const VirtualFunctions &At(std::optional<uint64_t> bytes) {
    auto [found, is_new] = known_.try_emplace(bytes);
    if (is_new && !bytes.has_value()) found->second.is_any = true;
    if (is_new && bytes.has_value()) {
      for (const auto &[table, entry] : entries_) {
        Add(module_.globals.find(table)->second, entry + *bytes, found->second);
      }
    }
    return found->second;
  }

 private:
  void NoteAll(const Instruction &instruction) {
    Note(instruction.operands);
    if (instruction.code == Code::kStore && IsOfTable(instruction)) {
      NoteGlobal(instruction.operands[0]);
    }
    if (instruction.code != Code::kAddress) return;
    // Any place of a table, if its address is computed here.
    const Value &base = instruction.operands[0];
    const Global *absl_nullable table = TableOf(base);
    if (table == nullptr) return;
    uint64_t size = SizeOf(Known(table->type));
    for (uint64_t at = 0; at < size; at += kAddressBytes) {
      entries_.emplace(base.name, at);
    }
  }
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as values are in values.
  void Note(std::span<const Value> values) {
    for (const Value &value : values) {
      Note(value);
      Note(value.elements);
    }
  }
  void Note(const Value &value) {
    if (TableOf(value) != nullptr) NoteGlobal(value);
  }
  void NoteGlobal(const Value &value) {
    if (GlobalOf(value) != nullptr) {
      entries_.emplace(value.name, value.number);
    }
  }
  const Global *absl_nullable GlobalOf(const Value &value) const {
    if (value.kind != Value::Kind::kGlobal) return nullptr;
    auto global = module_.globals.find(value.name);
    return global == module_.globals.end() ? nullptr : &global->second;
  }
  const Global *absl_nullable TableOf(const Value &value) const {
    return IsVirtualTable(value.name) ? GlobalOf(value) : nullptr;
  }
  void Add(const Global &table, uint64_t offset, VirtualFunctions &to) const {
    // The object has another table then, as this one ends before that. (That of
    // a std::type_info is declared without a length. That no call is of one of
    // them is left to prove, with `tables`.)
    if (offset >= SizeOf(Known(table.type))) return;
    if (!table.is_defined || !table.is_constant) {
      to.is_any = true;
      return;
    }
    auto address = table.addresses.find(offset);
    if (address == table.addresses.end()) return;
    auto function = module_.functions.find(address->second.name);
    if (function != module_.functions.end()) {
      to.functions.insert(function->first);
    }
  }

  const Module &module_;
  // The places in tables whose address the program has somewhere.
  absl::btree_set<std::pair<std::string_view, uint64_t>> entries_;
  // By At's `bytes`.
  absl::flat_hash_map<std::optional<uint64_t>, VirtualFunctions> known_;
};

// Finds the loads that take the address of a virtual function from a table.
class Reader {
 public:
  explicit Reader(const Module &module) : tables_(module) {}

  void Read(const Function &function) {
    places_.clear();
    for (const Block &block : function.blocks) {
      for (const Instruction &each : block.instructions) {
        if (each.code == Code::kLoad) ReadLoad(each);
        if (each.code == Code::kAddress) ReadStep(each);
      }
    }
  }
  absl::flat_hash_map<const Instruction *absl_nonnull, VirtualFunctions> Loads()
      && {
    return std::move(loads_);
  }

 private:
  // By register, how many bytes behind the place that the object has, if that
  // is known.
  using Places = absl::flat_hash_map<std::string_view, std::optional<uint64_t>>;

  void ReadLoad(const Instruction &load) {
    auto place = PlaceOf(load.operands[0]);
    if (place != places_.end() && SizeOf(Known(load.type)) <= kAddressBytes) {
      loads_.emplace(&load, tables_.At(place->second));
    }
    if (IsOfTable(load)) places_.emplace(load.result, 0);
  }
  void ReadStep(const Instruction &step) {
    auto place = PlaceOf(step.operands[0]);
    if (place == places_.end()) return;
    std::optional<uint64_t> from = place->second;
    std::optional<uint64_t> by = BytesOf(step);
    // (It may go back, as a number below 0 is a large one here.)
    places_.emplace(step.result, from.has_value() && by.has_value()
                                     ? std::optional(*from + *by)
                                     : std::nullopt);
  }
  // How far `step` goes, if it says so by one number.
  static std::optional<uint64_t> BytesOf(const Instruction &step) {
    // source: LLVM's getelementptr: the address, and how many of the type.
    constexpr size_t kOperands = 2;
    if (step.operands.size() != kOperands) return std::nullopt;
    const Value &index = step.operands[1];
    if (index.kind != Value::Kind::kNumber ||
        Known(index.type)->bits != kAddressBits) {
      return std::nullopt;
    }
    return index.number * SizeOf(Known(step.type));
  }
  Places::const_iterator PlaceOf(const Value &address) const {
    return address.kind == Value::Kind::kRegister ? places_.find(address.name)
                                                  : places_.end();
  }

  Tables tables_;
  // The registers that have the address of something in an object's table.
  Places places_;
  absl::flat_hash_map<const Instruction *absl_nonnull, VirtualFunctions> loads_;
};

}  // namespace

// source: Itanium C++ ABI, 5.1.4.
bool IsVirtualTable(std::string_view name) {
  return name.starts_with("_ZTV") || name.starts_with("_ZTC");
}

absl::flat_hash_map<const Instruction *absl_nonnull, VirtualFunctions>
VirtualFunctionsIn(const Module &module) {
  Reader reader(module);
  for (const auto &[name, function] : module.functions) reader.Read(function);
  return std::move(reader).Loads();
}

}  // namespace bedrock
