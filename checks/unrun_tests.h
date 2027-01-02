// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check that something runs each manual test
// (docs/rules/style/everything-through-bazel.md).
#ifndef GROUNDRULES_CHECKS_UNRUN_TESTS_H_
#define GROUNDRULES_CHECKS_UNRUN_TESTS_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// `bazel test //...` passes over a test with the tag `manual`, so another
// target or a workflow has to name it: in a build file, a .bzl file or a YAML
// file, as `:NAME` or as a target that a macro names after it (`:NAME_uml`).
// What a comment or a docstring names, nothing runs. The tag may be in a
// constant of any of these files, which goes by its name alone. The check does
// not see a test whose name or tag a macro makes, nor a suite that finds its
// tests by itself.
std::vector<TreeRefusal> UnrunTests(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_UNRUN_TESTS_H_
