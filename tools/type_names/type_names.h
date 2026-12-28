// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The C++ types that object files define, and the names that two of them share.
//
// If two types have one name, the linker keeps the code of one template or
// inline function for both, says nothing, and the program corrupts its memory.
#ifndef BEDROCK_TOOLS_TYPE_NAMES_TYPE_NAMES_H_
#define BEDROCK_TOOLS_TYPE_NAMES_TYPE_NAMES_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"

namespace bedrock {

struct DefinedType {
  // With its namespaces and classes.
  std::string name;
  // The same in every configuration of the build.
  std::string file;
  uint64_t line = 0;
  uint64_t size = 0;

  auto operator<=>(const DefinedType &) const = default;
};

// Of what `llvm-dwarfdump --debug-info` prints of one object file. Not in it
// are the types that no other file can name: those in a function or an unnamed
// namespace, and templates of them. Types of C are not either, whose names the
// linker never sees.
//
// Clang does not tell enough of two more. A `typedef struct {} Name;` that no
// variable has is missing, but not the templates of it. And so is a template of
// one that is only declared, such as the node of a std::map, but not the types
// in it.
absl::btree_set<DefinedType> TypesOf(std::string_view dump);

// One sentence for each name that has two definitions.
std::vector<std::string> SharedNames(const absl::btree_set<DefinedType> &types);

// One line for each type, which ParseTypes reads.
std::string FormatTypes(const absl::btree_set<DefinedType> &types);

// Reads what FormatTypes wrote.
absl::StatusOr<absl::btree_set<DefinedType>> ParseTypes(std::string_view lines);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TYPE_NAMES_TYPE_NAMES_H_
