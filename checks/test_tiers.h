// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the size and the timeout of each test
// (docs/rules/style/test-tiers.md).
#ifndef GROUNDRULES_CHECKS_TEST_TIERS_H_
#define GROUNDRULES_CHECKS_TEST_TIERS_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// Each test that a build file or a .bzl file declares gives its size and its
// timeout, and one that runs in a guest its size alone. A call that passes
// `**` on is passed over, and so is the call of a macro that takes no size: its
// tests are read where the macro declares them.
std::vector<TreeRefusal> ExplicitTestTier(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_TEST_TIERS_H_
