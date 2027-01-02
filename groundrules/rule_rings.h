// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Duties that may wait for each other: which of them to ask Z3 about together.
#ifndef GROUNDRULES_RULE_RINGS_H_
#define GROUNDRULES_RULE_RINGS_H_

#include <cstddef>
#include <vector>

#include "absl/types/span.h"
#include "groundrules/rule_form.h"
#include "groundrules/rule_kinds.h"

namespace groundrules {

// For each duty that may have to be kept before itself, by way of others that
// are each to be kept before an act: it, and then the others that are on such a
// way, as indices of `forms`. It goes by the words of an act, not by its
// phrases or states, so a way need not be one that the rules force.
std::vector<std::vector<size_t>> RingsOf(absl::Span<const RuleForm> forms,
                                         const Kinds &kinds);

}  // namespace groundrules

#endif  // GROUNDRULES_RULE_RINGS_H_
