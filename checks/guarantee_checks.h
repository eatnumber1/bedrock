// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The checks that the guarantee of a function is proved, and that what has none
// is listed.
#ifndef GROUNDRULES_CHECKS_GUARANTEE_CHECKS_H_
#define GROUNDRULES_CHECKS_GUARANTEE_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// The BUILD.bazel or .bzl file `text` names //bedrock:guarantee, without which
// no header can have a Guarantee, only in the `deps` of a target above a
// guarantees_here(), of a cc_test, or of a cc_library without `hdrs`, such as
// one of properties. So no library has a Guarantee that nothing proves, on
// which the proofs of the function's callers would rest
// (docs/rules/style/proofs-instead-of-tests.md). An alias or a constant is
// refused, since the check would not know its name.
std::vector<Refusal> GuaranteesProved(std::string_view path,
                                      std::string_view text);

// The BUILD.bazel file `text` of bedrock has a cc_library that is not
// `testonly`, and ends with proof_list_here(), which has a test of each library
// above it refuse a function that nothing proves and that its list does not
// have.
std::vector<Refusal> ProofListsLast(std::string_view path,
                                    std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_GUARANTEE_CHECKS_H_
