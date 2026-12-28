// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the repository rules that we define.
#ifndef GROUNDRULES_CHECKS_REPOSITORY_RULE_CHECKS_H_
#define GROUNDRULES_CHECKS_REPOSITORY_RULE_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// The implementation of each repository rule that the .bzl file `text` defines
// ends in `return rctx.repo_metadata(reproducible = True)` and has no other
// return, or a comment `# not reproducible: REASON` is directly above the rule
// (docs/rules/style/bazel-style.md).
std::vector<Refusal> RepositoryRulesReproducible(std::string_view path,
                                                 std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_REPOSITORY_RULE_CHECKS_H_
