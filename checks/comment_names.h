// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the names that a comment writes.
#ifndef GROUNDRULES_CHECKS_COMMENT_NAMES_H_
#define GROUNDRULES_CHECKS_COMMENT_NAMES_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// A CamelCase name in a comment of our C and C++ is one that the code has, a
// file's name, a status code of Abseil or a name of another project, which
// tools/comment_names_outside.txt lists with its source.
std::vector<TreeRefusal> CommentNames(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_COMMENT_NAMES_H_
