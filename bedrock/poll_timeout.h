// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_POLL_TIMEOUT_H_
#define BEDROCK_POLL_TIMEOUT_H_

#include <limits>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "bedrock/guarantee.h"

namespace bedrock::syscalls {

// `timeout` as poll(2) takes it: the whole milliseconds in it (so none, and no
// wait, for less than one), in an int, or -1 to wait for ever
// (absl::InfiniteDuration()). An error for a negative one, and for a finite
// one that an int does not hold.
absl::StatusOr<int> PollMilliseconds(absl::Duration timeout);

}  // namespace bedrock::syscalls

namespace bedrock {

// Proved, and one answer for each timeout:
// poll_proof/proof_only/any_timeout.cc.
template <>
struct Guarantee<&syscalls::PollMilliseconds> {
  static bool Allows(absl::Duration timeout,
                     const absl::StatusOr<int> &answer) {
    if (timeout == absl::InfiniteDuration()) {
      return answer.ok() && *answer == -1;
    }
    constexpr absl::Duration kLongest =
        absl::Milliseconds(std::numeric_limits<int>::max());
    if (timeout < absl::ZeroDuration() || timeout > kLongest) {
      return absl::IsInternal(answer.status());
    }
    if (!answer.ok() || *answer < 0) return false;
    absl::Duration whole = absl::Milliseconds(*answer);
    return whole <= timeout && timeout - whole < absl::Milliseconds(1);
  }
};

}  // namespace bedrock

// Code in namespace dcfs writes these names unqualified.
namespace dcfs {
// NOLINTNEXTLINE(google-build-using-namespace): they moved out of dcfs.
using namespace bedrock;
namespace syscalls {
// NOLINTNEXTLINE(google-build-using-namespace): they moved out of dcfs.
using namespace bedrock::syscalls;
}  // namespace syscalls
}  // namespace dcfs

#endif  // BEDROCK_POLL_TIMEOUT_H_
