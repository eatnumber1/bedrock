// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the files that comments and pages name.
#ifndef GROUNDRULES_CHECKS_CITED_FILES_H_
#define GROUNDRULES_CHECKS_CITED_FILES_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// A comment or a page that names a file of the project names one that is there.
// A mention is a path from the root of the tree that begins with one of its
// directories, and either ends in `.` and an extension or is two directories
// deep or more. It is good if the path of a file begins with it, as of
// `dcfs/backing.{h,cc}`, or if it names a file as the kernel's tree has them.
// Not read: docs/plan/, which tells what was,
// third_party/, data of tests, and the tests of tools, whose comments name the
// made-up files they write. Not seen: a file named without its directory, and a
// mention in a string (docs/rules/style/cite-by-symbol.md).
std::vector<TreeRefusal> CitedFiles(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_CITED_FILES_H_
