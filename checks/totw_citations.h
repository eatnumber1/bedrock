// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the Abseil Tips of the Week that a text cites by number.
#ifndef GROUNDRULES_CHECKS_TOTW_CITATIONS_H_
#define GROUNDRULES_CHECKS_TOTW_CITATIONS_H_

#include <vector>

#include "absl/types/span.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"

namespace groundrules {

// The number of each published tip, in order: those of the pinned archive,
// which //third_party/abseil_tips:index_test compares them with.
absl::Span<const int> PublishedTips();

// A tip that C, C++ or a document cites is published. `docs/plan/` is left out:
// it says what was once thought.
std::vector<TreeRefusal> TotwCitations(const SourceTree &tree);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_TOTW_CITATIONS_H_
