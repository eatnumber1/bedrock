// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Every check of this directory, over all the files of a project, as one
// function: those that read the tree, and those of source_checks.h for the
// files that no target has.
#ifndef GROUNDRULES_CHECKS_TREE_CHECKS_H_
#define GROUNDRULES_CHECKS_TREE_CHECKS_H_

#include <vector>

#include "checks/exceptions.h"
#include "checks/source_tree.h"
#include "groundrules/refusal.h"

namespace groundrules {

// What the checks refuse of `tree`, after `exceptions`. An exception for a file
// that the tree does not have is refused too. `shared` has the rule files of
// bedrock, which a link may name by their path there, as those of the
// project.
std::vector<Refusal> TreeChecks(const SourceTree &tree,
                                const SourceTree &shared,
                                const std::vector<Exception> &exceptions);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_TREE_CHECKS_H_
