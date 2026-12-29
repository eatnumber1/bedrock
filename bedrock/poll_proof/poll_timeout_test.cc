// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/poll_timeout.h"

#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "bedrock/proof/promised.h"
#include "bedrock/proof/proved_test.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

// So the promise allows an answer to each timeout. That the stand-in can give
// it is for the SOMETIMES of a caller's proof to show.
PROVED_TEST(PollTimeoutTest, AnswersAsPromised) {
  auto timeout = AnyOf<absl::Duration>::Make("timeout");
  // So a caller may give each one that the proof is of.
  EXPECT_TRUE(AnyOf<absl::Duration>::CanMake(timeout));
  absl::StatusOr<int> answer =
      Promised<&syscalls::PollMilliseconds>::Check(timeout);
  SOMETIMES(answer.ok() && *answer > 0);
  // A Duration counts in quarters of a nanosecond.
  SOMETIMES(absl::ZeroDuration() < timeout && timeout < absl::Nanoseconds(1));
  SOMETIMES(!answer.ok() && timeout > absl::ZeroDuration());
  SOMETIMES(!answer.ok() && timeout < absl::ZeroDuration());
}

// So a promise that would allow too much is seen here, not by a caller.
PROVED_TEST(PollTimeoutTest, IsPromisedOneAnswer) {
  auto timeout = AnyOf<absl::Duration>::Make("timeout");
  auto other = AnyOf<absl::StatusOr<int>>::Make("other");
  absl::StatusOr<int> answer = syscalls::PollMilliseconds(timeout);
  bool allowed = Promise<&syscalls::PollMilliseconds>::Allows(timeout, other);
  SOMETIMES(allowed && !other.ok());
  if (allowed) EXPECT_EQ(other.status().code(), answer.status().code());
  if (!other.ok() || !answer.ok()) return;
  SOMETIMES(allowed && *other > 0);
  if (allowed) EXPECT_EQ(*other, *answer);
}

}  // namespace
}  // namespace bedrock
