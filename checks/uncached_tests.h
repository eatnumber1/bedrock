// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the targets whose results Bazel cannot trust its cache for.
#ifndef GROUNDRULES_CHECKS_UNCACHED_TESTS_H_
#define GROUNDRULES_CHECKS_UNCACHED_TESTS_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// A target has no tag that takes it out of Bazel's cache or sandbox, or that
// pins it to this machine, and no `local = True`, and no test has the project's
// MODULE.bazel in its data: by the real path of that file it reaches the
// checkout, and reads what it does not declare. The check sees neither a tag
// that a macro adds nor another way to the checkout.
std::vector<TreeRefusal> UncachedTests(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_UNCACHED_TESTS_H_
