// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the overrides of a module below the root
// (docs/rules/style/module-bazel-pins.md).
#ifndef GROUNDRULES_CHECKS_MODULE_PINS_H_
#define GROUNDRULES_CHECKS_MODULE_PINS_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// Bazel reads only the overrides of the root module, so a module below it that
// tests the project has a copy of them: each one that names a version from the
// network, with that version, or a path of this machine in its place. It has no
// other that names a version, but for one of the project itself. Else the test
// is of a mixture that nobody uses. `tree` is one that WithoutNestedModules has
// not read.
std::vector<TreeRefusal> ModulePins(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_MODULE_PINS_H_
