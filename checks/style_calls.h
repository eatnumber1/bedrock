// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check that the C++ lint (//tools:style_checks.bzl) reads every C++ target
// of the project.
#ifndef GROUNDRULES_CHECKS_STYLE_CALLS_H_
#define GROUNDRULES_CHECKS_STYLE_CALLS_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// Each build file that declares a C++ target ends with style_findings_here(),
// which reads only the targets above it, or with that and proof_list_here() of
// //bedrock/proof:proof_list.bzl, and a style_checks_test names the
// findings of its package (docs/rules/style/structural-style-checks.md). A
// macro of the project's own .bzl files counts by what it calls. A package
// with no .cc and no .h needs neither, for the lint reads no C.
std::vector<TreeRefusal> StyleFindingsLast(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_STYLE_CALLS_H_
