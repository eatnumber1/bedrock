// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of the waits that end by the clock.
#ifndef GROUNDRULES_CHECKS_WAIT_TIMEOUT_CHECKS_H_
#define GROUNDRULES_CHECKS_WAIT_TIMEOUT_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// A wait of `text`, C or C++, that a timeout can end says why in a comment in
// its statement or directly above it (docs/rules/style/no-timers.md). The waits
// are the system calls that take a timeout, by any wrapper of the same name,
// those of io_uring and those of Abseil. One that ends at once or never, such
// as a poll with 0 or -1, has no timeout. A loop around a poll that ends at
// once is not seen.
std::vector<Refusal> WaitTimeoutsExplained(std::string_view path,
                                           std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_WAIT_TIMEOUT_CHECKS_H_
