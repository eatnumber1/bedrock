// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the warnings that a project silences.
#ifndef GROUNDRULES_CHECKS_WARNING_CHECKS_H_
#define GROUNDRULES_CHECKS_WARNING_CHECKS_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// A `#pragma clang diagnostic` or the like in C and C++, and each `-w` or
// `-Wno-X` in a build file or in a .bazelrc, is refused unless
// tools/warning_suppressions.txt has a row of its own for it, `PATH | FLAG OR
// PRAGMA | SCOPE | REASON`. A row that no line uses is refused too. The build
// files below third_party/, the bedrock.bazelrc that shared_files() compares
// with bedrock's, and a filter in a .bazelrc that names another repository,
// need no row (docs/rules/style/suppress-narrowly.md).
std::vector<TreeRefusal> WarningSuppressions(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_WARNING_CHECKS_H_
