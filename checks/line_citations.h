// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The checks of the places that cite this repository or the kernel by a line.
#ifndef GROUNDRULES_CHECKS_LINE_CITATIONS_H_
#define GROUNDRULES_CHECKS_LINE_CITATIONS_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// The prose and the comments of a project cite its files by a symbol and never
// by a line, as `path:12`, `path:1-2`, `path#L12` or `path#L1-L2`. Not read: a
// review or a report, which is of one commit, a generated page, what is under
// captures/ and what is under third_party/
// (docs/rules/style/cite-by-symbol.md).
std::vector<TreeRefusal> RepoLineCitations(const SourceTree &tree);

// The prose and the comments of a project cite a file of the kernel by a symbol
// or alone, never by a line, and never below a directory where a developer
// keeps the kernel (kernel_paths.h). A review or a report may have the lines
// (docs/rules/style/kernel-citation-form.md).
std::vector<TreeRefusal> KernelCitationForm(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_LINE_CITATIONS_H_
