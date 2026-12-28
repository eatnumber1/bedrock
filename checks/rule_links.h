// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The links of a project's rule files, docs/rules/TOPIC/NAME.md, and of its
// AGENTS.md
// (docs/rules/style/mechanize-rules.md).
#ifndef GROUNDRULES_CHECKS_RULE_LINKS_H_
#define GROUNDRULES_CHECKS_RULE_LINKS_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// Each link of such a file to its own repository names a file or a directory.
std::vector<TreeRefusal> RuleLinks(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_RULE_LINKS_H_
