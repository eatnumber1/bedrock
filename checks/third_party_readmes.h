// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check that says where our copies and pins of others' code come from.
#ifndef GROUNDRULES_CHECKS_THIRD_PARTY_READMES_H_
#define GROUNDRULES_CHECKS_THIRD_PARTY_READMES_H_

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// Each directory of third_party/ has a README.md. The refusal is of the
// directory's first file.
std::vector<TreeRefusal> ThirdPartyReadmes(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_THIRD_PARTY_READMES_H_
