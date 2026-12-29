// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_PROMISE_LIST_H_
#define BEDROCK_PROOF_PROMISE_LIST_H_

#include <string>
#include <string_view>

#include "absl/container/btree_set.h"

namespace bedrock {

// The symbols of the functions that `module` (llvm-dis) defines for other files
// to call. One that any file may define, in line or a template's, is not among
// them.
absl::btree_set<std::string> FunctionsDefinedIn(std::string_view module);

// One line for each function of either: "proved SYMBOL" if it is `promised`,
// and "no promise SYMBOL" if it is `defined` alone.
std::string PromiseList(const absl::btree_set<std::string> &defined,
                        const absl::btree_set<std::string> &promised);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_PROMISE_LIST_H_
