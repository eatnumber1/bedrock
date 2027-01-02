// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/program.h"

#include <array>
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
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/escaping.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "bedrock/equivalence/intrinsics.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/equivalence/twins.h"
#include "bedrock/status.h"

namespace bedrock {

namespace {

// source: C's char on every target of ours, 8 bits.
constexpr int kByte = 8;
// source: getelementptr of a member: the struct's address, 0 and the member.
constexpr size_t kMemberOperands = 3;

std::string_view AsText(const std::vector<uint8_t> &bytes) {
  // The same bytes, for a map that takes text.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  return {reinterpret_cast<const char *>(bytes.data()), bytes.size()};
}

// A struct of the program, which clang may have numbered.
const Type *absl_nullable FindStruct(const Module &module,
                                     std::string_view name) {
  auto found = module.structs.find(std::string(name));
  return found == module.structs.end() ? nullptr : found->second;
}

// Another name that what has the name `type` may have in `module`, or none.
std::string OtherName(const Module &module, std::string_view type,
                      TypeRef layout) {
  auto is_base = [](std::string_view name) {
    return absl::StrContains(name.substr(StructStem(name).size()), ".base");
  };
  for (const auto &[name, other] : module.structs) {
    if (name != type && StructStem(name) == StructStem(type) &&
        (is_base(name) || is_base(type) || ArePassedAlike(other, layout))) {
      return name;
    }
  }
  return "";
}

// A use of a member by another name of its struct would not be seen as one.
absl::Status CheckOneName(const Module &module, std::string_view type,
                          TypeRef layout) {
  std::string other = OtherName(module, type, layout);
  if (other.empty()) return absl::OkStatus();
  return InvalidArgumentErrorBuilder()
         << type << " may be " << other << ", too";
}

// The structs of which `spec` says more than that a member is kept apart: what
// may differ, or what is so without a proof.
absl::btree_set<std::string> StructsSpokenOf(const Spec &spec) {
  absl::btree_set<std::string> types;
  for (const Field &field : spec.fields) {
    if (!field.values.empty() || field.guard.has_value() ||
        field.range.has_value() || field.extent.has_value()) {
      types.insert(field.type);
    }
  }
  for (const auto &[function, differences] : spec.differences) {
    for (const Difference &difference : differences) {
      types.insert(difference.type);
    }
  }
  for (const auto *allocators : {&spec.allocators, &spec.releasers}) {
    for (const Allocator &allocator : *allocators) {
      types.insert(allocator.type);
    }
  }
  return types;
}

// What is said of one struct would be said of another that has lost its name.
absl::Status CheckTwins(const Module &module, const Spec &spec) {
  for (const std::string &type : StructsSpokenOf(spec)) {
    if (module.names_may_be_lost) {
      return InvalidArgumentErrorBuilder()
             << type << " may be another, too, which the linker gave its name: "
             << "the text has to come from program_text";
    }
    auto twins = module.twins.find(type);
    if (twins == module.twins.end()) continue;
    return InvalidArgumentErrorBuilder()
           << type << " may be " << *twins->second.begin()
           << ", too, which has the same members";
  }
  return absl::OkStatus();
}

// That the assembly of `module` is its own, and not what stands in for it.
absl::Status CheckAssembly(const Module &module) {
  if (module.stand_ins.empty()) return absl::OkStatus();
  return InvalidArgumentErrorBuilder()
         << "versions are compared with their assembly, not with stand-ins";
}

}  // namespace

absl::StatusOr<Program> Program::Create(const Module &before, const Module &now,
                                        const Spec &spec) {
  Program program(before, now, spec);
  RETURN_IF_ERROR(program.CheckNames());
  RETURN_IF_ERROR(CheckTwins(before, spec));
  RETURN_IF_ERROR(CheckTwins(now, spec));
  RETURN_IF_ERROR(CheckAssembly(before));
  RETURN_IF_ERROR(CheckAssembly(now));
  RETURN_IF_ERROR(program.AddFields());
  program.PlaceGlobals();
  program.FindEscaping();
  program.FindPointedTo();
  program.FindAccesses();
  return program;
}

// That an old name names one thing of the new program.
absl::Status Program::CheckNames() const {
  absl::btree_set<std::string> named;
  for (const auto &[now, old] : spec_->old_names) {
    auto is_there = [&](const std::string &name) {
      return ModuleOf(kNow).functions.contains(name) ||
             ModuleOf(kNow).globals.contains(name);
    };
    if (!is_there(now)) continue;
    if (!named.insert(old).second ||
        (is_there(old) && !spec_->old_names.contains(old))) {
      return InvalidArgumentErrorBuilder()
             << "the new program has another " << old;
    }
  }
  return absl::OkStatus();
}

std::optional<size_t> Program::OldMember(std::string_view type,
                                         size_t member) const {
  auto added = spec_->new_members.find(std::string(type));
  if (added == spec_->new_members.end()) return member;
  if (absl::c_linear_search(added->second, member)) return std::nullopt;
  return member -
         static_cast<size_t>(absl::c_count_if(
             added->second, [&](size_t other) { return other < member; }));
}

absl::Status Program::AddField(Field field, bool is_new_only) {
  const Type *before = FindStruct(ModuleOf(kBefore), field.type);
  const Type *now = FindStruct(ModuleOf(kNow), field.type);
  if (now == nullptr || field.member >= now->members.size()) {
    return InvalidArgumentErrorBuilder()
           << "no member " << field.member << " of " << field.type;
  }
  RETURN_IF_ERROR(CheckOneName(ModuleOf(kBefore), field.type,
                               before == nullptr ? now : before));
  RETURN_IF_ERROR(CheckOneName(ModuleOf(kNow), field.type, now));
  FieldMemory memory = {.name = absl::StrCat(field.type, ".", field.member)};
  memory.members[kNow] = field.member;
  memory.offset = OffsetOf(now, field.member);
  memory.cell = static_cast<int>(SizeOf(now->members[field.member])) * kByte;
  if (field.guard.has_value()) {
    memory.guard = FieldOf(kNow, now, *field.guard);
    if (!memory.guard.has_value() ||
        !fields_[*memory.guard].field.values.empty() ||
        fields_[*memory.guard].guard.has_value()) {
      return InvalidArgumentErrorBuilder()
             << "the guard of " << memory.name
             << " has to be a field before it that never differs";
    }
  }
  if (!is_new_only) {
    size_t member = OldMember(field.type, field.member).value_or(field.member);
    if (before == nullptr || member >= before->members.size()) {
      return InvalidArgumentErrorBuilder()
             << "the old program has no " << memory.name;
    }
    memory.members[kBefore] = member;
    memory.offset = OffsetOf(before, member);
  }
  memory.field = std::move(field);
  fields_.push_back(std::move(memory));
  return absl::OkStatus();
}

absl::Status Program::AddFields() {
  for (const Field &field : spec_->fields) {
    RETURN_IF_ERROR(AddField(field, false));
  }
  for (const auto &[name, now] : ModuleOf(kNow).structs) {
    const Type *before = FindStruct(ModuleOf(kBefore), name);
    if (before == nullptr) continue;
    auto added = spec_->new_members.find(name);
    size_t count = added == spec_->new_members.end() ? 0 : added->second.size();
    if (before->members.size() + count != now->members.size()) {
      return InvalidArgumentErrorBuilder()
             << name << " has another number of members";
    }
    for (size_t member = 0; member < now->members.size(); ++member) {
      std::optional<size_t> old = OldMember(name, member);
      if (!old.has_value()) {
        RETURN_IF_ERROR(AddField({.type = name, .member = member}, true));
        continue;
      }
      TypeRef type = now->members[member];
      if (SizeOf(type) != SizeOf(before->members[*old]) ||
          type->kind != before->members[*old]->kind) {
        return InvalidArgumentErrorBuilder()
               << name << " has another member " << member;
      }
      // One that moved has a memory of its own: elsewhere the old place is
      // that of another.
      if (OffsetOf(now, member) != OffsetOf(before, *old) &&
          !FieldOf(kNow, now, member).has_value()) {
        RETURN_IF_ERROR(AddField({.type = name, .member = member}, false));
      }
    }
  }
  return absl::OkStatus();
}

// NOLINTBEGIN(misc-no-recursion): it goes as deep as tables point to tables.
std::string Program::Contents(Version version, const Global &global) {
  std::string contents =
      absl::StrCat(SizeOf(Known(global.type)), ":",
                   absl::BytesToHexString(AsText(global.bytes)));
  for (const auto &[offset, value] : global.addresses) {
    absl::StrAppend(&contents, ",", offset, "=", Place(version, value.name),
                    "+", value.number);
  }
  for (const auto &[offset, size] : global.undefined) {
    absl::StrAppend(&contents, ",", offset, "=", size, "?");
  }
  return contents;
}
// NOLINTEND(misc-no-recursion)

// NOLINTBEGIN(misc-no-recursion): it goes as deep as tables point to tables.
std::string Program::SharedPlace(Version version, const std::string &name,
                                 std::string_view contents) {
  const Global &global = ModuleOf(version).globals.at(name);
  std::string old_name = OldName(version, name);
  Version other_version = version == kBefore ? kNow : kBefore;
  const Global *other = nullptr;
  for (const auto &[candidate, value] : ModuleOf(other_version).globals) {
    if (OldName(other_version, candidate) == old_name) other = &value;
  }
  bool is_same = other != nullptr && other->is_constant == global.is_constant &&
                 other->is_defined == global.is_defined &&
                 Contents(other_version, *other) == contents;
  return is_same ? absl::StrCat("@", old_name) : places_[version][name].address;
}
// NOLINTEND(misc-no-recursion)

// NOLINTBEGIN(misc-no-recursion): it goes as deep as tables point to tables.
std::string Program::Place(Version version, const std::string &name) {
  auto [found, is_new] = places_[version].try_emplace(name);
  if (!is_new) return found->second.address;
  auto global = ModuleOf(version).globals.find(name);
  if (global == ModuleOf(version).globals.end()) {
    std::string address = absl::StrCat("@", OldName(version, name));
    return (places_[version][name] = {.address = std::move(address)}).address;
  }
  // Until its contents are known, which may have its own address.
  found->second.address =
      absl::StrCat("@", version == kBefore ? "old" : "new", ":", name);
  std::string contents = Contents(version, global->second);
  std::string address;
  if (!spec().proved.empty()) {
    // Of one program each is its own. Two constants without an address of their
    // own may still be one: PlaceGlobal (term.h) is told so.
    address = absl::StrCat("@", OldName(version, name));
  } else if (global->second.is_unnamed) {
    address = absl::StrCat("@", contents);
  } else {
    address = SharedPlace(version, name, contents);
  }
  GlobalPlace place = {.address = std::move(address),
                       .global = &global->second};
  if (global->second.is_constant && global->second.is_defined &&
      global->second.undefined.empty()) {
    auto [table, is_new_table] =
        table_of_contents_.try_emplace(contents, tables_.size());
    if (is_new_table) {
      tables_.push_back(global->second.addresses.empty()
                            ? global->second.bytes
                            : std::vector<uint8_t>());
    }
    place.table = table->second;
  }
  by_address_[version][place.address] = name;
  return (places_[version][name] = std::move(place)).address;
}
// NOLINTEND(misc-no-recursion)

void Program::PlaceGlobals() {
  for (Version version : kVersions) {
    for (const auto &[name, global] : ModuleOf(version).globals) {
      Place(version, name);
    }
    for (const auto &[name, function] : ModuleOf(version).functions) {
      Place(version, name);
    }
    for (const std::string &name : ModuleOf(version).weak) {
      may_be_null_.insert(Place(version, name));
    }
  }
}

const GlobalPlace *absl_nullable Program::FindGlobal(
    Version version, std::string_view name) const {
  auto found = places_[version].find(name);
  return found == places_[version].end() ? nullptr : &found->second;
}

const GlobalPlace *absl_nullable Program::FindAddress(
    Version version, std::string_view address) const {
  auto found = by_address_[version].find(address);
  return found == by_address_[version].end()
             ? nullptr
             : FindGlobal(version, found->second);
}

std::string Program::OldName(Version version, std::string_view name) const {
  if (version == kNow) {
    auto found = spec_->old_names.find(std::string(name));
    if (found != spec_->old_names.end()) return found->second;
  }
  return std::string(name);
}

const Function *absl_nullable Program::FindFunction(
    Version version, std::string_view old_name) const {
  const auto &functions = ModuleOf(version).functions;
  if (version == kNow) {
    for (const auto &[now, old] : spec_->old_names) {
      if (old != old_name) continue;
      auto found = functions.find(now);
      if (found != functions.end()) return &found->second;
    }
  }
  auto found = functions.find(std::string(old_name));
  // One with this name may have had another.
  return found == functions.end() || OldName(version, old_name) != old_name
             ? nullptr
             : &found->second;
}

bool Program::IsInlined(std::string_view callee,
                        std::string_view function) const {
  auto found = spec_->inlined.find(std::string(callee));
  return found != spec_->inlined.end() &&
         (found->second.empty() ||
          found->second.contains(std::string(function)));
}

std::optional<size_t> Program::FieldOf(Version version, TypeRef type,
                                       size_t member) const {
  for (size_t i = 0; i < fields_.size(); ++i) {
    if (fields_[i].members[version] == member &&
        fields_[i].field.type == type->name) {
      return i;
    }
  }
  return std::nullopt;
}

uint64_t Program::Offset(Version version, TypeRef type, size_t member) const {
  if (version == kNow && !type->name.empty()) {
    const Type *before = FindStruct(ModuleOf(kBefore), type->name);
    std::optional<size_t> old = OldMember(type->name, member);
    if (before != nullptr && old.has_value()) return OffsetOf(before, *old);
  }
  return OffsetOf(type, member);
}

uint64_t Program::OldSize(Version version, uint64_t size) const {
  if (version == kBefore) return size;
  for (const auto &[name, members] : spec_->new_members) {
    const Type *before = FindStruct(ModuleOf(kBefore), name);
    const Type *now = FindStruct(ModuleOf(kNow), name);
    if (before != nullptr && now != nullptr && SizeOf(now) == size) {
      return SizeOf(before);
    }
  }
  return size;
}

// NOLINTBEGIN(misc-no-recursion): it goes as deep as structs are in structs.
bool Program::HoldsField(TypeRef type) const {
  return absl::c_any_of(fields_,
                        [&](const FieldMemory &memory) {
                          return memory.field.type == type->name;
                        }) ||
         absl::c_any_of(type->members,
                        [&](TypeRef member) { return HoldsField(member); });
}
// NOLINTEND(misc-no-recursion)

bool Program::IsPromised(std::span<const std::string> before,
                         std::span<const std::string> now) {
  // source: LLVM's language: these say how a call is made.
  constexpr std::array<std::string_view, 4> kWays = {"byval", "sret", "inreg",
                                                     "elementtype"};
  auto is_way = [&](std::string_view promise) {
    return absl::c_any_of(
        kWays, [&](std::string_view way) { return promise.starts_with(way); });
  };
  return absl::c_all_of(now,
                        [&](const std::string &promise) {
                          return absl::c_linear_search(before, promise);
                        }) &&
         absl::c_all_of(before, [&](const std::string &promise) {
           return !is_way(promise) || absl::c_linear_search(now, promise);
         });
}

bool Program::WasSizeOf(uint64_t size) const {
  return absl::c_any_of(spec_->new_members, [&](const auto &entry) {
    return SizeOfStruct(kBefore, entry.first) == size &&
           SizeOfStruct(kNow, entry.first) > size;
  });
}

uint64_t Program::SizeOfStruct(Version version, const std::string &name) const {
  const Type *type = FindStruct(ModuleOf(version), name);
  return type == nullptr ? 0 : SizeOf(type);
}

bool Program::IsSizeOfStruct(Version version, uint64_t size) const {
  return absl::c_any_of(ModuleOf(version).structs, [&](const auto &entry) {
    return SizeOf(entry.second) == size;
  });
}

bool Program::HasGrownTo(const std::string &type, uint64_t size) const {
  const Type *now = FindStruct(ModuleOf(kNow), type);
  return now != nullptr && SizeOf(now) == size &&
         spec_->new_members.contains(type);
}

const Allocator *absl_nullable Program::FindAllocator(
    const Block &block, const Instruction &instruction) const {
  // A global may have the name of a register.
  auto made_by = [&](const Value &value) {
    auto made = absl::c_find_if(block.instructions, [&](const auto &other) {
      return value.kind == Value::Kind::kRegister && other.result == value.name;
    });
    return made == block.instructions.end() ? nullptr : &*made;
  };
  const Instruction *load = made_by(instruction.callee);
  if (load == nullptr || load->code != Code::kLoad) return nullptr;
  const Instruction *member = made_by(load->operands[0]);
  if (member == nullptr || member->code != Code::kAddress ||
      member->operands.size() != kMemberOperands) {
    return nullptr;
  }
  for (const auto *allocators : {&spec_->allocators, &spec_->releasers}) {
    for (const Allocator &allocator : *allocators) {
      if (allocator.type == member->type->name &&
          allocator.member == member->operands[2].number) {
        return &allocator;
      }
    }
  }
  return nullptr;
}

// NOLINTBEGIN(misc-no-recursion): it goes as deep as structs are in structs.
std::vector<Program::Span> Program::SpansOf(Version version, size_t field,
                                            uint64_t size) const {
  const std::string &wanted = fields_[field].field.type;
  absl::btree_set<Span> spans;
  auto find = [&](auto &self, TypeRef type, uint64_t offset) -> void {
    if (type->name == wanted) {
      spans.insert({.offset = offset});
    } else if (type->kind == Type::Kind::kArray) {
      TypeRef member = type->members[0];
      if (member->name == wanted) {
        spans.insert({.offset = offset, .size = type->count * SizeOf(member)});
        return;
      }
      for (uint64_t i = 0; i < type->count && !IsScalar(member); ++i) {
        self(self, member, offset + (i * SizeOf(member)));
      }
    } else if (type->kind == Type::Kind::kStruct) {
      for (size_t i = 0; i < type->members.size(); ++i) {
        self(self, type->members[i], offset + Offset(version, type, i));
      }
    }
  };
  for (const auto &[name, type] : ModuleOf(version).structs) {
    if (SizeOf(type) == size) find(find, type, 0);
  }
  return {spans.begin(), spans.end()};
}
// NOLINTEND(misc-no-recursion)

const Access *absl_nullable Program::FindAccess(
    Version version, std::string_view old_name) const {
  const Function *function = FindFunction(version, old_name);
  if (function == nullptr || function->blocks.empty()) return nullptr;
  return &accesses_[version].at(function->name);
}

Access Program::DirectAccess(Version version, const Function &function) const {
  Access access;
  auto all = [&](absl::btree_set<size_t> &set, uint64_t size) {
    for (size_t i = 0; i < fields_.size(); ++i) {
      if (!SpansOf(version, i, size).empty()) set.insert(i);
    }
  };
  absl::flat_hash_map<std::string, size_t> field_of;  // registers
  for (const Block &block : function.blocks) {
    for (const Instruction &instruction : block.instructions) {
      if (instruction.code != Code::kAddress ||
          instruction.operands.size() < kMemberOperands) {
        continue;
      }
      TypeRef type = Known(instruction.type);
      for (const Value &index : std::span(instruction.operands).subspan(2)) {
        if (type->kind == Type::Kind::kStruct) {
          // `Runner` refuses such an address, if it is ever made.
          if (index.number >= type->members.size()) break;
          std::optional<size_t> field = FieldOf(version, type, index.number);
          if (field.has_value()) field_of[instruction.result] = *field;
          type = type->members[index.number];
        } else if (!type->members.empty()) {
          type = type->members[0];
        }
      }
    }
  }
  for (const Block &block : function.blocks) {
    for (const Instruction &instruction : block.instructions) {
      const std::string &callee = instruction.callee.name;
      if (instruction.code == Code::kCall) {
        auto known = ModuleOf(version).functions.find(callee);
        bool is_inside = instruction.callee.kind == Value::Kind::kGlobal &&
                         known != ModuleOf(version).functions.end() &&
                         !known->second.blocks.empty();
        if (!RunsLlvmAlone(callee) && !is_inside) {
          access.goes_outside = true;
        }
        if (const Allocator *allocator = FindAllocator(block, instruction)) {
          // Its new structs are zero.
          uint64_t size = allocator->sizes.empty() ? 0 : 1;
          for (size_t i : allocator->sizes) {
            bool is_known =
                i < instruction.operands.size() &&
                instruction.operands[i].kind == Value::Kind::kNumber;
            size *= is_known ? instruction.operands[i].number : 0;
          }
          all(access.writes, size);
        } else if (callee.starts_with("llvm.mem") &&
                   instruction.operands[2].kind == Value::Kind::kNumber) {
          all(access.writes, instruction.operands[2].number);
          if (!callee.starts_with("llvm.memset")) {
            all(access.reads, instruction.operands[2].number);
          }
        }
      }
      for (size_t i = 0; i < instruction.operands.size(); ++i) {
        auto field = field_of.find(instruction.operands[i].name);
        if (instruction.operands[i].kind != Value::Kind::kRegister ||
            field == field_of.end()) {
          continue;
        }
        bool is_store = instruction.code == Code::kStore && i == 1;
        if (!is_store) access.reads.insert(field->second);
        if (instruction.code != Code::kLoad) {
          access.writes.insert(field->second);
        }
      }
    }
  }
  return access;
}

void Program::FindPointedTo() {
  for (Version version : kVersions) {
    auto look = [&](const Value &value) {
      if (value.kind == Value::Kind::kGlobal &&
          ModuleOf(version).functions.contains(value.name)) {
        pointed_to_.insert(OldName(version, value.name));
      }
    };
    for (const auto &[name, global] : ModuleOf(version).globals) {
      for (const auto &[offset, address] : global.addresses) look(address);
    }
    for (const auto &[name, function] : ModuleOf(version).functions) {
      for (const Block &block : function.blocks) {
        for (const Instruction &instruction : block.instructions) {
          for (const Value &operand : instruction.operands) look(operand);
        }
      }
    }
  }
}

absl::btree_set<std::string> Program::CalledThroughPointers(
    Version version) const {
  absl::btree_set<std::string> called = pointed_to_;
  std::vector<std::string> open(called.begin(), called.end());
  auto add_called_by = [&](const Block &block) {
    for (const Instruction &instruction : block.instructions) {
      if (instruction.callee.kind != Value::Kind::kGlobal) continue;
      std::string name = OldName(version, instruction.callee.name);
      if (called.insert(name).second) open.push_back(name);
    }
  };
  while (!open.empty()) {
    const Function *function = Known(FindFunction(version, open.back()));
    open.pop_back();
    for (const Block &block : function->blocks) add_called_by(block);
  }
  return called;
}

void Program::FindAccesses() {
  // Adds `added` to `access`, and says whether that is anything new.
  auto add = [](Access &access, const Access &added) {
    auto size = [&] {
      return access.reads.size() + access.writes.size() +
             (access.goes_outside ? 1 : 0);
    };
    size_t before = size();
    access.reads.insert(added.reads.begin(), added.reads.end());
    access.writes.insert(added.writes.begin(), added.writes.end());
    access.goes_outside = access.goes_outside || added.goes_outside;
    return size() != before;
  };
  for (Version version : kVersions) {
    auto &accesses = accesses_[version];
    for (const auto &[name, function] : ModuleOf(version).functions) {
      accesses[name] = DirectAccess(version, function);
    }
    Access &unknown = unknown_[version];
    unknown.goes_outside = true;
    bool changed = true;
    while (changed) {
      changed = false;
      for (const std::string &name : pointed_to_) {
        const Access *access = FindAccess(version, name);
        if (access != nullptr && add(unknown, *access)) changed = true;
      }
      for (const auto &[name, function] : ModuleOf(version).functions) {
        for (const Block &block : function.blocks) {
          for (const Instruction &instruction : block.instructions) {
            if (instruction.code != Code::kCall ||
                RunsLlvmAlone(instruction.callee.name) ||
                FindAllocator(block, instruction) != nullptr) {
              continue;
            }
            auto callee = ModuleOf(version).functions.find(
                instruction.callee.kind == Value::Kind::kGlobal
                    ? instruction.callee.name
                    : "");
            bool is_known = callee != ModuleOf(version).functions.end() &&
                            !callee->second.blocks.empty();
            changed = add(accesses[name],
                          is_known ? accesses[callee->first] : unknown) ||
                      changed;
          }
        }
      }
    }
  }
}

const absl::btree_set<std::string> &Program::Escaping(
    const Function &function) const {
  return escaping_.at(&function);
}

void Program::FindEscaping() {
  for (Version version : kVersions) {
    for (const auto &[name, function] : ModuleOf(version).functions) {
      absl::btree_set<std::string> &escaping = escaping_[&function];
      // What each register is an address in.
      absl::flat_hash_map<std::string, std::string> variable;
      // A block may stand before that of what it uses, so until nothing is new.
      size_t known = 0;
      do {
        known = variable.size();
        for (const Block &block : function.blocks) {
          for (const Instruction &instruction : block.instructions) {
            if (instruction.code == Code::kAlloca) {
              variable[instruction.result] = instruction.result;
              continue;
            }
            bool is_intrinsic = instruction.code == Code::kCall &&
                                RunsLlvmAlone(instruction.callee.name);
            for (size_t i = 0; i < instruction.operands.size(); ++i) {
              const Value &operand = instruction.operands[i];
              if (operand.kind != Value::Kind::kRegister) continue;
              auto found = variable.find(operand.name);
              if (found == variable.end()) continue;
              std::string of = found->second;
              if (instruction.code == Code::kLoad || is_intrinsic ||
                  (instruction.code == Code::kStore && i == 1)) {
                continue;
              }
              if (instruction.code == Code::kAddress) {
                variable[instruction.result] = of;
                continue;
              }
              escaping.insert(of);
            }
          }
        }
      } while (variable.size() != known);
    }
  }
}

}  // namespace bedrock
