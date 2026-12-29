// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// syscalls::PollMilliseconds for the proofs of its callers: any answer at all
// that it promises. ../poll_timeout_test.cc proves that of the real one.
#include <cstdint>
#include <type_traits>

#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "bedrock/poll_proof/any_answer.h"
#include "bedrock/poll_proof/poll_timeout_promise.h"
#include "bedrock/poll_timeout.h"
#include "bedrock/proof/crucible.h"

namespace bedrock {

// NOLINTNEXTLINE(misc-use-internal-linkage): the linker resolves the name.
absl::StatusOr<int> AnyPromised(absl::Duration timeout) __asm__(
    "_ZN7bedrock8syscalls16PollMillisecondsEN4absl12lts_202608178DurationE");
static_assert(std::is_same_v<decltype(AnyPromised),
                             decltype(syscalls::PollMilliseconds)>);
absl::StatusOr<int> AnyPromised(absl::Duration timeout) {
  absl::StatusOr<int> answer = AnyAnswer();
  CrucibleAssume(static_cast<uint8_t>(MayBePollMilliseconds(timeout, answer)),
                 __FILE__, 0);
  return answer;
}

}  // namespace bedrock
