// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the tests that decide by how long something took.
#ifndef GROUNDRULES_CHECKS_TIME_VERDICT_CHECKS_H_
#define GROUNDRULES_CHECKS_TIME_VERDICT_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// A comparison in `text`, the C or C++ of a test, of a time that was measured
// has a comment `lower bound: REASON` in its statement or directly above it
// (docs/rules/style/load-agnostic-tests.md). A time that was measured is a
// difference or a sum with a reading of a clock in it, or a name of the file
// that holds one. A reading may come from a function of the file. Two readings
// may be compared with each other: which came first is no question of speed.
//
// Not seen: a reading that a function of another file returns, and a comparison
// in a function that gets the time as an argument.
std::vector<Refusal> TimeVerdictsExplained(std::string_view path,
                                           std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_TIME_VERDICT_CHECKS_H_
