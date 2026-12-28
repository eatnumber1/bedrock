// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The rows of a list that a project keeps for a check: fields with `|` between
// them, and comments that begin with `#`.
#ifndef GROUNDRULES_CHECKS_TABLE_ROWS_H_
#define GROUNDRULES_CHECKS_TABLE_ROWS_H_

#include <string>
#include <string_view>
#include <vector>

#include "checks/source_tree.h"

namespace groundrules {

// The fields of each row of the file `path` of `tree`, without the blanks
// around them. A file that the tree does not have has no row.
std::vector<std::vector<std::string>> TableRows(const SourceTree &tree,
                                                std::string_view path);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_TABLE_ROWS_H_
