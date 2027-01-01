// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which member of which struct, or which variable, an address is that of. It
// asks only how a function makes it, and follows none through memory or calls.
//
// What lies there is a cell. All objects of a type share those of its members,
// and so do types with the same members, which llvm-link gives one name
// (twins.h): two members may be taken for one, and one is never taken for two.
// A member is taken to be used only by its name or with its whole struct, as
// README.md says of those that are kept apart.
#ifndef BEDROCK_EQUIVALENCE_PLACES_H_
#define BEDROCK_EQUIVALENCE_PLACES_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/container/flat_hash_map.h"
#include "bedrock/equivalence/ir.h"

namespace bedrock {

// Whether this may be how clang writes a union: as its largest member, and
// bytes for the rest. Its name says nothing, as it may be that of a struct with
// the same members. The other members are then used by names that it has not.
bool MayBeUnion(TypeRef type);

// What is so many bytes behind an address.
struct Part {
  uint64_t offset = 0;
  // Of Places::names. None if this can't be told: then it may be any.
  std::optional<size_t> cell = {};
  auto operator<=>(const Part &) const = default;
};

// The cells of a program.
class Places {
 public:
  explicit Places(const Module &module ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : module_(&module) {}

  // Such as "struct.ops 1", "@variable" or "function %variable". A struct has
  // the name of the first one with these members that was asked for.
  const std::vector<std::string> &names() const ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return names_;
  }
  // The cell of a member of a struct. None of a class that is a base and whose
  // whole one is not in the program.
  std::optional<size_t> Member(TypeRef type, size_t member);

 private:
  friend class FunctionPlaces;

  // What an address is that of: `offset` bytes into something of `type`. Of
  // what is no struct `cell` is the cell, and a struct has those of its
  // members.
  struct Spot {
    TypeRef type;
    uint64_t offset = 0;
    std::optional<size_t> cell = {};
  };
  // Some bytes of a spot, from `begin` to before `end`.
  struct Range {
    uint64_t begin = 0;
    uint64_t end = 0;
  };

  size_t CellNamed(const std::string &key, std::string name);
  // The same number for two types only if they have the same members.
  size_t ShapeOf(TypeRef type);
  std::optional<Spot> SpotOfGlobal(const Value &address);
  void AddParts(const Spot &spot, Range range, std::vector<Part> &parts);

  std::vector<size_t> CellsIn(const Spot &spot, uint64_t size);

  const Module *absl_nonnull module_;
  std::vector<std::string> names_;
  absl::flat_hash_map<std::string, size_t> cells_;
  absl::flat_hash_map<std::string, size_t> shapes_;
  absl::flat_hash_map<TypeRef, size_t> shape_of_;
};

// The addresses in one function.
class FunctionPlaces {
 public:
  FunctionPlaces(Places &places ABSL_ATTRIBUTE_LIFETIME_BOUND,
                 const Function &function ABSL_ATTRIBUTE_LIFETIME_BOUND);

  // What the `size` bytes at `address` are, a value in the function: at least
  // one part, in order. If there are two for one offset, the bytes are of both:
  // the program uses them by two names.
  std::vector<Part> PartsAt(const Value &address, uint64_t size);

  // What `address` may be that of itself: a member or a variable that is no
  // struct. In a constant the address of a struct is that of its first member,
  // too.
  std::vector<size_t> ScalarsAt(const Value &address);
  // All that is from `address` to the end of what it is in.
  std::vector<size_t> CellsFrom(const Value &address);

 private:
  using Spot = Places::Spot;

  // By the object that the address is in, and by what the address names.
  std::vector<Spot> Spots(const Value &address);
  // The spots by what the objects are that the address is in.
  std::vector<Spot> ObjectSpots(const Value &address);
  // By the types that a getelementptr names itself.
  std::optional<Spot> NamedSpot(const Instruction &step);
  const Instruction *absl_nullable MakerOf(const Value &address) const;

  Places *absl_nonnull places_;
  const Function *absl_nonnull function_;
  absl::flat_hash_map<std::string_view, const Instruction *absl_nonnull>
      made_by_;  // by register
};

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_PLACES_H_
