// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whether each command of Bazel gives the repositories the same environment.
#ifndef GROUNDRULES_CHECKS_REPO_ENV_LINES_H_
#define GROUNDRULES_CHECKS_REPO_ENV_LINES_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// Each line of the .bazelrc that gives `--repo_env` to some commands only. A
// repository that reads the variable is then made again at each change from
// `bazel build` to `bazel query` or back, and the build analyses what uses it
// again. A file that the .bazelrc imports is not read.
std::vector<TreeRefusal> RepoEnvLines(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_REPO_ENV_LINES_H_
