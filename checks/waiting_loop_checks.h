// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the loops that wait by the clock or try again and again.
#ifndef GROUNDRULES_CHECKS_WAITING_LOOP_CHECKS_H_
#define GROUNDRULES_CHECKS_WAITING_LOOP_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// Whether WaitingLoopsExcused knows the language of `path`: C, C++, shell and
// Python.
bool HasKnownLoops(std::string_view path);

// A loop of `text` that sleeps or counts attempts says in a comment, inside it
// or directly above it, who approved it or why nothing better can be known; one
// that sleeps alone may say what cannot signal
// (docs/rules/style/no-retry-loops.md).
std::vector<Refusal> WaitingLoopsExcused(std::string_view path,
                                         std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_WAITING_LOOP_CHECKS_H_
