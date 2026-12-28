// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of what licence a file is under.
#ifndef GROUNDRULES_CHECKS_LICENCE_CHECKS_H_
#define GROUNDRULES_CHECKS_LICENCE_CHECKS_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// Each source names its licence on its first line, or on the second after a
// shebang. Ours is PolyForm-Noncommercial-1.0.0. A project that has code under
// another one lists that licence in tools/licenses_allowed.txt, `ID | REASON`,
// and the file in tools/third_party_files.txt, `PATH | ID | ROLE | WHERE FROM`.
// If a part of the licence is a GPL or an LGPL, the role says that the file
// does not ship (docs/rules/licenses/spdx-licenses.md).
std::vector<TreeRefusal> SpdxLicenses(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_LICENCE_CHECKS_H_
