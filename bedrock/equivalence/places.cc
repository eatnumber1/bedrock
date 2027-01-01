// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/places.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/strip.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/twins.h"

namespace bedrock {
namespace {

// source: x86-64, arm64 and every other machine of ours.
constexpr int kAddressBits = 64;

// source: C's char on every target of ours, 8 bits.
constexpr int kByte = 8;

// source: LLVM's getelementptr: the address, and how many of the type it is
// behind that. What follows goes into the type.
constexpr size_t kFirstIndex = 1;

// Whether this may be how clang writes a union: as its largest member, and
// bytes for the rest. Its name says nothing, as it may be that of a struct with
// the same members. The other members are then used by names that it has not.
bool MayBeUnion(TypeRef type) {
  if (type->members.size() == 1) return true;
  return type->members.size() == 2 &&
         type->members[1]->kind == Type::Kind::kArray &&
         type->members[1]->members[0]->bits == kByte;
}

// Whether clang made the type for what a variable begins with, so that no use
// of the variable names it.
// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as types are in types.
bool IsMadeForValue(TypeRef type) {
  if (type->kind == Type::Kind::kArray) {
    return IsMadeForValue(type->members[0]);
  }
  return type->kind == Type::Kind::kStruct && type->name.empty();
}

// Whether an address may be kept in one.
bool HoldsAddress(TypeRef type) {
  return type->kind == Type::Kind::kPointer ||
         (type->kind == Type::Kind::kInteger && type->bits == kAddressBits);
}

// Of an index that is no number the first one, as all of an array is one cell.
uint64_t NumberOf(const Value &index) {
  return index.kind == Value::Kind::kNumber ? index.number : 0;
}

// How many bytes `step` goes on, or nothing if that may be to anywhere.
std::optional<uint64_t> BytesOf(const Instruction &step) {
  std::span<const Value> indices =
      std::span(step.operands).subspan(kFirstIndex);
  TypeRef type = Known(step.type);
  bool is_number = absl::c_all_of(indices, [](const Value &index) {
    return index.kind == Value::Kind::kNumber;
  });
  if (!is_number && IsScalar(type) && !HoldsAddress(type)) return std::nullopt;
  uint64_t bytes = NumberOf(indices[0]) * SizeOf(type);
  for (const Value &index : indices.subspan(1)) {
    if (type->kind == Type::Kind::kStruct) {
      if (index.number >= type->members.size()) return std::nullopt;
      bytes += OffsetOf(type, index.number);
      type = type->members[index.number];
    } else {
      if (type->members.empty()) return std::nullopt;
      type = type->members[0];
      bytes += NumberOf(index) * SizeOf(type);
    }
  }
  return bytes;
}

}  // namespace

size_t Places::CellNamed(const std::string &key, std::string name) {
  auto [found, is_new] = cells_.try_emplace(key, names_.size());
  if (is_new) names_.push_back(std::move(name));
  return found->second;
}

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as types are in types.
size_t Places::ShapeOf(TypeRef type) {
  if (auto found = shape_of_.find(type); found != shape_of_.end()) {
    return found->second;
  }
  std::string shape =
      absl::StrCat(static_cast<int>(type->kind), " ", type->bits, " ",
                   type->count, " ", type->is_packed ? "packed" : "");
  for (TypeRef member : type->members) {
    absl::StrAppend(&shape, " #", ShapeOf(member));
  }
  size_t number = shapes_.try_emplace(shape, shapes_.size()).first->second;
  shape_of_.emplace(type, number);
  return number;
}

std::optional<size_t> Places::Member(TypeRef type, size_t member) {
  // A class that is the base of another, without the room at its end: all that
  // uses it names the class.
  std::string_view name = type->name;
  if (absl::StrContains(name.substr(StructStem(name).size()), ".base")) {
    if (!absl::ConsumeSuffix(&name, ".base")) return std::nullopt;
    auto whole = module_->structs.find(std::string(name));
    if (whole == module_->structs.end()) return std::nullopt;
    type = whole->second;
  }
  return CellNamed(
      absl::StrCat(ShapeOf(type), " ", member),
      absl::StrCat(type->name.empty() ? "{}" : type->name, " ", member));
}

std::optional<Places::Spot> Places::SpotOfGlobal(const Value &address) {
  auto global = module_->globals.find(address.name);
  if (global == module_->globals.end()) return std::nullopt;
  TypeRef type = Known(global->second.type);
  if (IsMadeForValue(type)) return std::nullopt;
  std::string name = absl::StrCat("@", address.name);
  return Spot{
      .type = type, .offset = address.number, .cell = CellNamed(name, name)};
}

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as types are in types.
void Places::AddParts(const Spot &spot, Range range, std::vector<Part> &parts) {
  uint64_t size = SizeOf(spot.type);
  if (spot.offset >= range.end || spot.offset + size <= range.begin) return;
  TypeRef type = spot.type;
  if (type->kind == Type::Kind::kStruct && !MayBeUnion(type)) {
    for (size_t i = 0; i < type->members.size(); ++i) {
      AddParts({.type = type->members[i],
                .offset = spot.offset + OffsetOf(type, i),
                .cell = Member(type, i)},
               range, parts);
    }
    return;
  }
  // chosen: more than any struct of our programs has in an array.
  constexpr uint64_t kMost = 1024;
  if (type->kind == Type::Kind::kArray && type->count <= kMost) {
    uint64_t step = SizeOf(type->members[0]);
    for (uint64_t i = 0; i < type->count; ++i) {
      AddParts({.type = type->members[0],
                .offset = spot.offset + (i * step),
                .cell = spot.cell},
               range, parts);
    }
    return;
  }
  Part part = {.offset = std::max(spot.offset, range.begin) - range.begin};
  // One that begins before the bytes, or ends after them, is used in part.
  if (HoldsAddress(type) && spot.offset >= range.begin &&
      spot.offset + size <= range.end) {
    part.cell = spot.cell;
  }
  // Of bytes side by side that can't be told it is enough to say so once.
  if (part.cell.has_value() || parts.empty() || parts.back().cell.has_value()) {
    parts.push_back(part);
  }
}

std::vector<size_t> Places::CellsIn(const Spot &spot, uint64_t size) {
  std::vector<Part> parts;
  AddParts({.type = spot.type, .cell = spot.cell},
           {.begin = spot.offset, .end = spot.offset + size}, parts);
  std::vector<size_t> cells;
  for (const Part &part : parts) {
    if (part.cell.has_value()) cells.push_back(*part.cell);
  }
  return cells;
}

FunctionPlaces::FunctionPlaces(Places &places, const Function &function)
    : places_(&places), function_(&function) {
  for (const Block &block : function.blocks) {
    for (const Instruction &instruction : block.instructions) {
      if (instruction.code == Code::kAlloca ||
          instruction.code == Code::kAddress) {
        made_by_.emplace(instruction.result, &instruction);
      }
    }
  }
}

const Instruction *absl_nullable FunctionPlaces::MakerOf(
    const Value &address) const {
  if (address.kind != Value::Kind::kRegister) return nullptr;
  auto found = made_by_.find(address.name);
  return found == made_by_.end() ? nullptr : found->second;
}

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as addresses are made.
std::vector<FunctionPlaces::Spot> FunctionPlaces::ObjectSpots(
    const Value &address) {
  if (address.kind == Value::Kind::kGlobal) {
    std::optional<Spot> spot = places_->SpotOfGlobal(address);
    return spot.has_value() ? std::vector<Spot>{*spot} : std::vector<Spot>();
  }
  const Instruction *maker = MakerOf(address);
  if (maker == nullptr) return {};
  if (maker->code == Code::kAlloca) {
    std::string name = absl::StrCat(function_->name, " %", maker->result);
    return {
        {.type = Known(maker->type), .cell = places_->CellNamed(name, name)}};
  }
  std::optional<uint64_t> bytes = BytesOf(*maker);
  if (!bytes.has_value()) return {};
  std::vector<Spot> spots = ObjectSpots(maker->operands[0]);
  if (const Instruction *base = MakerOf(maker->operands[0])) {
    std::optional<Spot> named = NamedSpot(*base);
    if (named.has_value()) spots.push_back(*named);
  }
  for (Spot &spot : spots) spot.offset += *bytes;
  return spots;
}

std::optional<FunctionPlaces::Spot> FunctionPlaces::NamedSpot(
    const Instruction &step) {
  if (step.code != Code::kAddress) return std::nullopt;
  Spot spot = {.type = Known(step.type)};
  bool is_named = false;
  for (const Value &index : std::span(step.operands).subspan(kFirstIndex + 1)) {
    if (spot.type->kind == Type::Kind::kStruct) {
      if (index.number >= spot.type->members.size()) return std::nullopt;
      is_named = true;
      spot.cell = places_->Member(spot.type, index.number);
      spot.type = spot.type->members[index.number];
    } else {
      if (spot.type->members.empty()) return std::nullopt;
      spot.type = spot.type->members[0];
    }
  }
  if (!is_named && spot.type->kind != Type::Kind::kStruct) return std::nullopt;
  return spot;
}

std::vector<FunctionPlaces::Spot> FunctionPlaces::Spots(const Value &address) {
  std::vector<Spot> spots = ObjectSpots(address);
  if (const Instruction *maker = MakerOf(address)) {
    std::optional<Spot> named = NamedSpot(*maker);
    if (named.has_value()) spots.push_back(*named);
  }
  return spots;
}

std::vector<size_t> FunctionPlaces::ScalarsAt(const Value &address) {
  std::vector<size_t> cells;
  for (const Spot &spot : Spots(address)) {
    bool is_struct = spot.type->kind == Type::Kind::kStruct;
    if (is_struct && spot.offset == 0 && address.kind != Value::Kind::kGlobal) {
      continue;
    }
    absl::c_copy(places_->CellsIn(spot, kAddressBits / kByte),
                 std::back_inserter(cells));
  }
  return cells;
}

std::vector<size_t> FunctionPlaces::CellsFrom(const Value &address) {
  std::vector<size_t> cells;
  for (const Spot &spot : Spots(address)) {
    absl::c_copy(places_->CellsIn(spot, SizeOf(spot.type)),
                 std::back_inserter(cells));
  }
  return cells;
}

std::vector<Part> FunctionPlaces::PartsAt(const Value &address, uint64_t size) {
  auto parts_of = [&](const Spot &spot) {
    std::vector<Part> parts;
    places_->AddParts({.type = spot.type, .cell = spot.cell},
                      {.begin = spot.offset, .end = spot.offset + size}, parts);
    uint64_t left =
        SizeOf(spot.type) - std::min(SizeOf(spot.type), spot.offset);
    if (left < size) parts.push_back({.offset = left});
    return parts;
  };
  auto is_known = [](const Part &part) { return part.cell.has_value(); };
  absl::btree_set<Part> parts;
  const Instruction *maker = MakerOf(address);
  std::optional<Spot> named;
  if (maker != nullptr) named = NamedSpot(*maker);
  if (named.has_value()) {
    for (const Part &part : parts_of(*named)) parts.insert(part);
  }
  // What the address names itself is enough. Then what is not known of the
  // object is not asked for: whoever uses it by another name does not know it
  // either.
  bool is_enough = !parts.empty() && absl::c_all_of(parts, is_known);
  for (const Spot &spot : ObjectSpots(address)) {
    for (const Part &part : parts_of(spot)) {
      if (!is_enough || is_known(part)) parts.insert(part);
    }
  }
  if (parts.empty()) parts.insert(Part{});
  return {parts.begin(), parts.end()};
}

}  // namespace bedrock
