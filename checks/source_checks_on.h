// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whether a project runs the checks of source_checks.h at all. Without its line
// in the .bazelrc each build passes, and no one would see that they stopped.
#ifndef GROUNDRULES_CHECKS_SOURCE_CHECKS_ON_H_
#define GROUNDRULES_CHECKS_SOURCE_CHECKS_ON_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// The .bazelrc of the project turns the aspect of defs.bzl on for every build
// and not for one configuration only, or a file that it imports does.
std::vector<TreeRefusal> SourceChecksOn(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_SOURCE_CHECKS_ON_H_
