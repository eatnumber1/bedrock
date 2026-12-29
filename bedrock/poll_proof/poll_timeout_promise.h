// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What syscalls::PollMilliseconds promises, once, for all that need it: its
// proof and its test (poll_timeout_test.cc), the stand-in that its callers are
// proved with (proof_only/poll_timeout_stand_in.cc), and what the proof of
// syscalls::poll asks of the call that it makes.
#ifndef BEDROCK_POLL_PROOF_POLL_TIMEOUT_PROMISE_H_
#define BEDROCK_POLL_PROOF_POLL_TIMEOUT_PROMISE_H_

#include <limits>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"

namespace bedrock {

// Whether PollMilliseconds(timeout) may give `answer`: -1 for ever, an error
// for what poll(2) cannot be told, and else the whole milliseconds in it. That
// the error has no errno is a check of the test alone, but the stand-in's has
// none either.
inline bool MayBePollMilliseconds(absl::Duration timeout,
                                  const absl::StatusOr<int> &answer) {
  if (timeout == absl::InfiniteDuration()) return answer.ok() && *answer == -1;
  constexpr absl::Duration kLongest =
      absl::Milliseconds(std::numeric_limits<int>::max());
  if (timeout < absl::ZeroDuration() || timeout > kLongest) {
    return absl::IsInternal(answer.status());
  }
  if (!answer.ok() || *answer < 0) return false;
  absl::Duration whole = absl::Milliseconds(*answer);
  return whole <= timeout && timeout - whole < absl::Milliseconds(1);
}

}  // namespace bedrock

#endif  // BEDROCK_POLL_PROOF_POLL_TIMEOUT_PROMISE_H_
