// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_GUARANTEE_LIST_H_
#define BEDROCK_PROOF_GUARANTEE_LIST_H_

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
// Not those of Abseil and of libc++, and not those of the C library and of the
// stubs that guarantee_list.cc names, which are taken to do no harm.
absl::StatusOr<absl::btree_set<std::string>> GlobalsReachedFrom(
    std::string_view entry, std::string_view module);

struct Guarantees {
  // The library's functions, and those of its functions that have a guarantee.
  absl::btree_set<std::string> defined;
  absl::btree_set<std::string> guaranteed;
  // What GlobalsReachedFrom gives for the proof of `guaranteed`: clang may have
  // put one of them in line there, and left it out.
  absl::btree_set<std::string> globals;
};

// One line for each: "proved SYMBOL" for a function that is `guaranteed`, "no
// guarantee SYMBOL" for one that is `defined` alone, and "global SYMBOL".
std::string GuaranteeList(const Guarantees &guarantees);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_GUARANTEE_LIST_H_
