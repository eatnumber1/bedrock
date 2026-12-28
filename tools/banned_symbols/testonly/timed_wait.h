// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_BANNED_SYMBOLS_TESTONLY_TIMED_WAIT_H_
#define BEDROCK_TOOLS_BANNED_SYMBOLS_TESTONLY_TIMED_WAIT_H_

#include "absl/synchronization/mutex.h"

namespace bedrock {

// Waits for `changed` by the clock, which no_timers.txt bans.
bool WaitsByTheClock(absl::CondVar &changed, absl::Mutex &mutex);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_BANNED_SYMBOLS_TESTONLY_TIMED_WAIT_H_
