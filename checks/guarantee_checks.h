// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check that the guarantee of a function is proved.
#ifndef GROUNDRULES_CHECKS_GUARANTEE_CHECKS_H_
#define GROUNDRULES_CHECKS_GUARANTEE_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// The BUILD.bazel or .bzl file `text` names //bedrock:guarantee, without which
// no header can have a Guarantee, only in the `deps` of a target above a
// guarantees_here(), of a cc_test, or of a cc_library that has no header of its
// own package, such as one of properties. So no library has a Guarantee that
// nothing proves, on which the proofs of the function's callers would rest
// (docs/rules/style/proofs-instead-of-tests.md), but for one that takes a
// textual header of another package: whether that is proved there is not looked
// at. An alias or a constant is refused, since the check would not know its
// name.
std::vector<Refusal> GuaranteesProved(std::string_view path,
                                      std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_GUARANTEE_CHECKS_H_
