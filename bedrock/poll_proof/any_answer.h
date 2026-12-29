// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_POLL_PROOF_ANY_ANSWER_H_
#define BEDROCK_POLL_PROOF_ANY_ANSWER_H_

#include <cstdint>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "bedrock/proof/proved_test.h"

namespace bedrock {

// Any whole number of nanoseconds, and both infinite ones. Not covered: the
// quarters of a nanosecond that an absl::Duration can also have.
inline absl::Duration AnyDuration() {
  // By definition: 10^9.
  constexpr uint32_t kNanosecondsInSecond = 1'000'000'000;
  if (Either("infinite")) {
    return Either("negative") ? -absl::InfiniteDuration()
                              : absl::InfiniteDuration();
  }
  return absl::Seconds(static_cast<int64_t>(Any64("seconds"))) +
         absl::Nanoseconds(Any32UpTo("nanoseconds", kNanosecondsInSecond - 1));
}

// Any number, or an error of any code of Abseil's.
inline absl::StatusOr<int> AnyAnswer() {
  constexpr auto kLastCode =
      static_cast<uint32_t>(absl::StatusCode::kUnauthenticated);
  if (Either("an error")) {
    // The likely one by a choice of its own, for the few values of gtest's run.
    auto code = Either("internal") ? absl::StatusCode::kInternal
                                   : static_cast<absl::StatusCode>(
                                         1 + Any32UpTo("code", kLastCode - 1));
    return absl::Status(code, "");
  }
  return static_cast<int>(Any32("number"));
}

}  // namespace bedrock

#endif  // BEDROCK_POLL_PROOF_ANY_ANSWER_H_
