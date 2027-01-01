// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_CONTRACT_LIST_H_
#define BEDROCK_PROOF_CONTRACT_LIST_H_

#include <string>
#include <string_view>

#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"

namespace bedrock {

// The symbols of the functions that `module` (llvm-dis) defines for other files
// to call. One that any file may define, in line or a template's, is not among
// them.
absl::btree_set<std::string> FunctionsDefinedIn(std::string_view module);

// The symbols of the variables, not constant ones, that the function `entry`
// may read or change: those that its text in `module` (llvm-dis) names, or the
// text of what it names, and so on. An error if `module` does not define it.
// Not those of Abseil, of libc++, of the C library and of the stubs
// (`proof_...`), which are taken to do no harm.
absl::StatusOr<absl::btree_set<std::string>> GlobalsReachedFrom(
    std::string_view entry, std::string_view module);

struct Contracts {
  // The library's functions, and those of its functions that have a contract.
  absl::btree_set<std::string> defined;
  absl::btree_set<std::string> contracted;
  // What GlobalsReachedFrom gives for the proof of `contracted`: clang may have
  // put one of them in line there, and left it out.
  absl::btree_set<std::string> globals;
};

// One line for each: "proved SYMBOL" for a function that is `contracted`, "no
// contract SYMBOL" for one that is `defined` alone, and "global SYMBOL".
std::string ContractList(const Contracts &contracts);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_CONTRACT_LIST_H_
