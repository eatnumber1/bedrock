// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_REPLACED_NAMES_H_
#define BEDROCK_PROOF_REPLACED_NAMES_H_

#include <string>
#include <string_view>

#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"

namespace bedrock {

// The symbols that a module defines and others may use.
struct DefinedNames {
  absl::btree_set<std::string> all;
  // Those that are not weak.
  absl::btree_set<std::string> strong;
};

// Of the bitcode at `module`, as the llvm-nm at `nm` lists them.
absl::StatusOr<DefinedNames> NamesDefinedIn(std::string_view nm,
                                            std::string_view module);

// The symbols that both define, one a line. One that is weak on both sides, a
// function in line from a header, is not one of them.
std::string ReplacedNames(const DefinedNames &roots, const DefinedNames &rest);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_REPLACED_NAMES_H_
