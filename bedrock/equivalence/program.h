// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Two versions of a program and how the names of one are those of the other.
#ifndef BEDROCK_EQUIVALENCE_PROGRAM_H_
#define BEDROCK_EQUIVALENCE_PROGRAM_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/spec.h"

namespace bedrock {

// It is the index of arrays that have something of each version.
// NOLINTNEXTLINE(cppcoreguidelines-use-enum-class): an index is a number.
enum Version : uint8_t { kBefore = 0, kNow = 1 };
inline constexpr std::array kVersions = {kBefore, kNow};

// A field that has a memory of its own, in which the address of the struct is
// the address.
struct FieldMemory {
  Field field = {};
  // By version; absent where the struct has no such member.
  std::array<std::optional<size_t>, 2> members = {};
  uint64_t offset =
      0;  // in the old struct, or the new one's if only that has it
  std::string name = {};
  int cell = 0;                      // its bits
  std::optional<size_t> guard = {};  // by its index
};

// The fields that a function, or one that it calls, reads and writes.
struct Access {
  absl::btree_set<size_t> reads = {};
  absl::btree_set<size_t> writes = {};
  // Whether something is called that is not part of the program, which may free
  // memory.
  bool goes_outside = false;
};

// Where a symbol of the program is, and what is there.
struct GlobalPlace {
  // The two versions have one address with the same name only if it has the
  // same bytes in both.
  std::string address = {};
  const Global *absl_nullable global = nullptr;
  std::optional<size_t> table = {};  // of a constant
};

class Program {
 public:
  static absl::StatusOr<Program> Create(const Module &before, const Module &now,
                                        const Spec &spec);

  const Module &ModuleOf(Version version) const { return *modules_[version]; }
  // Whether there may be nothing at `address`, the name of its term.
  bool MayBeNull(std::string_view address) const {
    return may_be_null_.contains(address);
  }
  const Spec &spec() const { return *spec_; }
  const std::vector<FieldMemory> &fields() const ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return fields_;
  }
  // The bytes of each table. None of one with addresses.
  const std::vector<std::vector<uint8_t>> &tables() const
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return tables_;
  }

  const GlobalPlace *absl_nullable FindGlobal(Version version,
                                              std::string_view name) const;
  // By GlobalPlace::address.
  const GlobalPlace *absl_nullable FindAddress(Version version,
                                               std::string_view address) const;

  // The name of a function in the old program, by its name in `version`.
  std::string OldName(Version version, std::string_view name) const;
  // The function that an old name names.
  const Function *absl_nullable FindFunction(Version version,
                                             std::string_view old_name) const;
  // Whether the proof of `function` follows into `callee`. Both names are old.
  bool IsInlined(std::string_view callee, std::string_view function) const;

  // The memory of member `member` of `type`.
  std::optional<size_t> FieldOf(Version version, TypeRef type,
                                size_t member) const;
  // Where a member is in the old struct, or in the new one if only that has it.
  uint64_t Offset(Version version, TypeRef type, size_t member) const;
  // The size of the old struct where `size` is that of the new. Another thing
  // may have that size by chance.
  uint64_t OldSize(Version version, uint64_t size) const;
  // Whether `type` is or holds a struct with a field.
  bool HoldsField(TypeRef type) const;
  // Whether the old version promised all that the new one does, and both have
  // the same of what is no promise, such as that a function is given a copy.
  static bool IsPromised(std::span<const std::string> before,
                         std::span<const std::string> now);
  // Whether a struct had `size` bytes that has grown.
  bool WasSizeOf(uint64_t size) const;
  // The size of the struct `name`, or 0 if there is none.
  uint64_t SizeOfStruct(Version version, const std::string &name) const;
  // Whether any struct has `size` bytes.
  bool IsSizeOfStruct(Version version, uint64_t size) const;
  // Whether `type` has grown to `size` bytes.
  bool HasGrownTo(const std::string &type, uint64_t size) const;
  // Where the structs with this field are in a struct of `size` bytes, as in
  // the old program: the first one and how many bytes they are, or 1 for one.
  struct Span {
    uint64_t offset = 0;
    uint64_t size = 1;
    auto operator<=>(const Span &) const = default;
  };
  std::vector<Span> SpansOf(Version version, size_t field, uint64_t size) const;
  // By the old name. None of a function that is only declared.
  const Access *absl_nullable FindAccess(Version version,
                                         std::string_view old_name) const
      ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // Of a function of this version, which has blocks.
  const Access &AccessOf(Version version, const Function &function) const
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return accesses_[version].at(function.name);
  }
  // Of what is not known: it may call each function whose address is anywhere.
  const Access &AccessOfUnknown(Version version) const
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return unknown_[version];
  }
  // The old names of those functions.
  const absl::btree_set<std::string> &pointed_to() const
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return pointed_to_;
  }
  // Those, what they call by name, what that calls, and so on.
  absl::btree_set<std::string> CalledThroughPointers(Version version) const;
  // The allocator or releaser that `instruction` of `block` calls, through the
  // member that it has just read.
  const Allocator *absl_nullable FindAllocator(
      const Block &block, const Instruction &instruction) const;

  // The variables on the stack whose address goes further than to a load or a
  // store.
  const absl::btree_set<std::string> &Escaping(const Function &function) const
      ABSL_ATTRIBUTE_LIFETIME_BOUND;

 private:
  Program(const Module &before, const Module &now,
          const Spec &spec ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : modules_({&before, &now}), spec_(&spec) {}

  absl::Status CheckNames() const;
  absl::Status AddFields();
  absl::Status AddField(Field field, bool is_new_only);
  void PlaceGlobals();
  std::string Contents(Version version, const Global &global);
  std::string Place(Version version, const std::string &name);
  // The address of a global that has one of its own: the same as in the other
  // version, if that has it with the same `contents`.
  std::string SharedPlace(Version version, const std::string &name,
                          std::string_view contents);
  void FindEscaping();
  void FindPointedTo();
  void FindAccesses();
  Access DirectAccess(Version version, const Function &function) const;
  std::optional<size_t> OldMember(std::string_view type, size_t member) const;

  std::array<const Module *absl_nonnull, 2> modules_;
  absl::btree_set<std::string> may_be_null_;
  const Spec *absl_nonnull spec_;
  std::vector<FieldMemory> fields_;
  std::vector<std::vector<uint8_t>> tables_;
  absl::btree_map<std::string, size_t> table_of_contents_;
  std::array<absl::btree_map<std::string, GlobalPlace, std::less<>>, 2> places_;
  std::array<absl::flat_hash_map<std::string, std::string>, 2> by_address_;
  absl::flat_hash_map<const Function *absl_nonnull,
                      absl::btree_set<std::string>>
      escaping_;
  // By the name in that version.
  std::array<absl::btree_map<std::string, Access>, 2> accesses_;
  std::array<Access, 2> unknown_;
  absl::btree_set<std::string> pointed_to_;
};

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_PROGRAM_H_
