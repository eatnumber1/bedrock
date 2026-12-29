// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include <array>
#include <cstddef>
#include <cstdint>

#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "bedrock/poll_proof/any_answer.h"
#include "bedrock/poll_proof/poll_timeout_promise.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_proof/expect.h"
#include "bedrock/syscalls_proof/libc_calls.h"

namespace bedrock {
namespace {

// syscalls::poll waits as long as it was asked to, whatever PollMilliseconds
// answers of what it promises: poll(2) gets the timeout, or is not called, and
// then the caller gets the error. gtest does not run this: there is no C
// library to fake.
PROOF(PollTimeoutProofTest, WaitsAsLongAsAsked) {
  AnyDescriptor fd("fd");
  auto events = static_cast<int16_t>(AnyInt("events"));
  absl::Duration timeout = AnyDuration();
  std::array<syscalls::PollEntry, 1> entries = {
      {{.fd = fd.get(), .events = events}}};
  // The caller's timeout.
  absl::StatusOr<int> count = syscalls::poll(entries, timeout);
  bool refused = g_libc.calls == 0;
  SOMETIMES(refused);
  if (refused) {
    EXPECT_FALSE(count.ok());
    EXPECT_TRUE(MayBePollMilliseconds(timeout, count));
    return;
  }
  constexpr size_t kTimeout = 5;
  auto asked = static_cast<int>(g_libc.last.arguments[kTimeout]);
  EXPECT_TRUE(MayBePollMilliseconds(timeout, asked));
  SOMETIMES(timeout == absl::InfiniteDuration());
  SOMETIMES(asked > 0);
  ExpectNumber(count,
               CallOf(Libc::kPoll, fd.number, int{events}, 0, 0, 1, asked));
}

}  // namespace
}  // namespace bedrock
