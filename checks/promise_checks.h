// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check that what a function promises is proved.
#ifndef GROUNDRULES_CHECKS_PROMISE_CHECKS_H_
#define GROUNDRULES_CHECKS_PROMISE_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// The BUILD.bazel or .bzl file `text` names //bedrock:promise, without which no
// header can have a Promise, only in the `deps` of a target above a
// promises_here(), of a cc_test, or of a cc_library without `hdrs`, such as one
// of properties. So no library has a Promise that nothing proves, on which the
// proofs of the function's callers would rest
// (docs/rules/style/proofs-instead-of-tests.md). An alias or a constant is
// refused, since the check would not know its name.
std::vector<Refusal> PromisesProved(std::string_view path,
                                    std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_PROMISE_CHECKS_H_
