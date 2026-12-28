// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the lists that the other checks compare the tree with.
#ifndef GROUNDRULES_CHECKS_LIST_CHECKS_H_
#define GROUNDRULES_CHECKS_LIST_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// A .txt file that is a list says whether it only shrinks, in a line that
// grows_tool reads (grows/grows.h), or `# shrink-only: no` below a comment that
// says why it does not. That tool judges only the lists that a commit touches,
// so it never sees one that nobody marked. An empty file or a generated one is
// no list.
std::vector<Refusal> ShrinkOnlyMarkers(std::string_view path,
                                       std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_LIST_CHECKS_H_
