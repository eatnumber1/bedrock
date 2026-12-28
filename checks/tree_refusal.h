// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a check of the whole tree finds.
#ifndef GROUNDRULES_CHECKS_TREE_REFUSAL_H_
#define GROUNDRULES_CHECKS_TREE_REFUSAL_H_

#include <string>

#include "groundrules/refusal.h"

namespace groundrules {

struct TreeRefusal {
  std::string path;  // the file it is about, by which an exception names it
  Refusal refusal;
};

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_TREE_REFUSAL_H_
