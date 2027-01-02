// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof: crux-llvm was tried, and a division by any refill at all takes it
// too long. So allowance_proof has any times, but a burst of 3 at most and a
// refill of 100 seconds. Here they are as a program would set them.
#include "bedrock/allowance.h"

#include <cstdint>
#include <optional>

#include "absl/time/time.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Optional;

TEST(AllowanceTest, TakesALargeBurstAndARefillOfAPartOfASecond) {
  constexpr uint32_t kBurst = 1000;
  constexpr absl::Duration kRefill = absl::Microseconds(1500);
  AllowanceOptions options = {.burst = kBurst, .refill = kRefill};
  Allowance allowance(kBurst);
  absl::Time first = absl::UnixEpoch();
  for (uint32_t i = 0; i < kBurst; ++i) {
    EXPECT_THAT(allowance.Take(options, first), Optional(0));
  }
  EXPECT_EQ(allowance.Take(options, first), std::nullopt);
  EXPECT_EQ(allowance.held_back(), 1);

  absl::Time two_later = first + (2 * kRefill);
  EXPECT_THAT(allowance.Take(options, two_later), Optional(1));
  EXPECT_THAT(allowance.Take(options, two_later), Optional(0));
  EXPECT_EQ(allowance.Take(options, two_later), std::nullopt);

  EXPECT_THAT(allowance.Take(options, first + absl::Hours(1)), Optional(1));
  EXPECT_EQ(allowance.left(), kBurst - 1);
  // The clock is set back, which costs nothing of what is left.
  EXPECT_THAT(allowance.Take(options, first), Optional(0));
  EXPECT_EQ(allowance.left(), kBurst - 2);
}

}  // namespace
}  // namespace bedrock
