// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The checks of how our Starlark refuses: a package's refusals.bzl has a
// function X_refusal for each way to misuse its macros, which returns None or
// `refusal(WHAT, FIX, RULE)`, and the macro passes that to fail().
#ifndef GROUNDRULES_CHECKS_STARLARK_REFUSALS_H_
#define GROUNDRULES_CHECKS_STARLARK_REFUSALS_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// Each return of a function X_refusal in a refusals.bzl is None or a call of
// refusal(), whose rule is a string literal that names a file of the tree: a
// .md file, `FILE.md#ANCHOR`, `FILE.md, "HEADING"` or `FILE.bzl, "MACRO: ARG"`,
// for an argument that the docstring of MACRO documents.
std::vector<TreeRefusal> RefusalClause(const SourceTree &tree);

// In the .bzl files of a package that has a refusals.bzl, fail() takes one call
// of an X_refusal that the file loads by its own name, or a variable that only
// such calls set. Of a refusals.bzl, only a function refusal() fails. A failure
// through a macro or a rule is not seen, nor whether an `if` guards the call.
std::vector<TreeRefusal> FailTakesRefusals(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_STARLARK_REFUSALS_H_
