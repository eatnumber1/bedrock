// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check for binary files (docs/rules/style/no-binary-blobs.md).
#ifndef GROUNDRULES_CHECKS_BINARY_FILES_H_
#define GROUNDRULES_CHECKS_BINARY_FILES_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// No file of the tree is one that git holds for binary. A row of the list of
// exceptions for this check names russ and the date (ParseExceptions).
std::vector<TreeRefusal> BinaryFiles(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_BINARY_FILES_H_
