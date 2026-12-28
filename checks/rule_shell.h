// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the shell of the Bazel rules.
#ifndef GROUNDRULES_CHECKS_RULE_SHELL_H_
#define GROUNDRULES_CHECKS_RULE_SHELL_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// No target is a shell script, by sh_test or another. A genrule runs one
// statement, and no rule of ours runs a script by run_shell: a script of
// several statements has no test and belongs in a program
// (docs/rules/style/cpp-over-shell.md). Read are the strings that a `genrule()`
// has in its cmd or its cmd_bash, which Bazel prefers, so not a command that a
// variable holds.
std::vector<TreeRefusal> ShellInRules(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_RULE_SHELL_H_
