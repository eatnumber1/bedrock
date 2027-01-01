// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check that the contract of a function is proved.
#ifndef GROUNDRULES_CHECKS_CONTRACT_CHECKS_H_
#define GROUNDRULES_CHECKS_CONTRACT_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// The BUILD.bazel or .bzl file `text` names //bedrock:contract, without which
// no header can have a Contract, only in the `deps` of a target above a
// contracts_here(), of a cc_test, or of a cc_library without `hdrs`, such as
// one of properties. So no library has a Contract that nothing proves, on which
// the proofs of the function's callers would rest
// (docs/rules/style/proofs-instead-of-tests.md). An alias or a constant is
// refused, since the check would not know its name.
std::vector<Refusal> ContractsProved(std::string_view path,
                                     std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_CONTRACT_CHECKS_H_
