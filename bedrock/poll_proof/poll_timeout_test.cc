// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/poll_timeout.h"

#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "bedrock/poll_proof/any_answer.h"
#include "bedrock/poll_proof/poll_timeout_promise.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/status.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

// So the promise allows an answer to each timeout. That the stand-in can give
// it is for the SOMETIMES of a caller's proof to show.
PROVED_TEST(PollTimeoutTest, AnswersAsPromised) {
  absl::Duration timeout = AnyDuration();
  absl::StatusOr<int> answer = syscalls::PollMilliseconds(timeout);
  EXPECT_TRUE(MayBePollMilliseconds(timeout, answer));
  if (!answer.ok()) EXPECT_FALSE(GetErrnoFromStatus(answer.status()).ok());
  SOMETIMES(answer.ok() && *answer > 0);
  SOMETIMES(!answer.ok() && timeout > absl::ZeroDuration());
  SOMETIMES(!answer.ok() && timeout < absl::ZeroDuration());
}

// So a promise that would allow too much is seen here, not by a caller.
PROVED_TEST(PollTimeoutTest, IsPromisedOneAnswer) {
  absl::Duration timeout = AnyDuration();
  absl::StatusOr<int> other = AnyAnswer();
  absl::StatusOr<int> answer = syscalls::PollMilliseconds(timeout);
  bool allowed = MayBePollMilliseconds(timeout, other);
  SOMETIMES(allowed && !other.ok());
  if (allowed) EXPECT_EQ(other.ok(), answer.ok());
  if (!other.ok() || !answer.ok()) return;
  SOMETIMES(allowed && *other > 0);
  if (allowed) EXPECT_EQ(*other, *answer);
}

}  // namespace
}  // namespace bedrock
