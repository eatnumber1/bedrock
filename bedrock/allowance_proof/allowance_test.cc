// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/allowance.h"

#include <algorithm>
#include <cstdint>
#include <optional>

#include "absl/time/time.h"
#include "bedrock/proof/proved_test.h"

namespace bedrock {
namespace {

// chosen: how long one more takes, as a number of seconds that the divisions of
// the proof can be done with.
constexpr uint32_t kRefill = 100;
// chosen: a burst of each size up to this, as each makes the proof longer.
constexpr uint32_t kMostBurst = 3;

absl::Time At(int64_t seconds) { return absl::FromUnixSeconds(seconds); }

// An allowance of which the whole burst was used at `first`.
struct UsedUp {
  AllowanceOptions options;
  Allowance allowance;
};
UsedUp UseUp(uint32_t burst, absl::Time first) {
  UsedUp used = {.options = {.burst = burst, .refill = absl::Seconds(kRefill)},
                 .allowance = Allowance(burst)};
  for (uint32_t i = 0; i < burst; ++i) {
    EXPECT_TRUE(used.allowance.Take(used.options, first) == 0);
  }
  return used;
}

// Whenever the first messages and the next one are: a burst passes, then one
// for each refill, and what was held back is told.
PROOF(AllowanceTest, PassesABurstAndThenOneForEachRefill) {
  uint32_t burst = 1 + Any32UpTo("burst", kMostBurst - 1);
  uint32_t first = Any32("first");
  uint32_t later = Any32("later");
  UsedUp used = UseUp(burst, At(first));
  EXPECT_FALSE(used.allowance.Take(used.options, At(first)).has_value());
  std::optional<uint64_t> taken =
      used.allowance.Take(used.options, At(int64_t{first} + later));
  EXPECT_TRUE(taken.has_value() == (later >= kRefill));
  if (taken.has_value()) {
    EXPECT_TRUE(*taken == 1);
    EXPECT_TRUE(used.allowance.left() == std::min(later / kRefill, burst) - 1);
    EXPECT_TRUE(used.allowance.held_back() == 0);
  } else {
    EXPECT_TRUE(used.allowance.held_back() == 2);
  }
  SOMETIMES(later == kRefill);
  SOMETIMES(later / kRefill > burst);
}

// The part of a refill that has passed counts, whenever somebody asks.
PROOF(AllowanceTest, KeepsThePartOfARefill) {
  uint32_t first = Any32("first");
  uint32_t early = Any32UpTo("early", kRefill - 1);
  int64_t later = int64_t{early} + Any32("more");
  UsedUp used = UseUp(1, At(first));
  EXPECT_FALSE(used.allowance.Take(used.options, At(int64_t{first} + early))
                   .has_value());
  bool is_due = later >= int64_t{kRefill};
  std::optional<uint64_t> taken =
      used.allowance.Take(used.options, At(first + later));
  EXPECT_TRUE(taken.has_value() == is_due);
  SOMETIMES(early > 0 && later == int64_t{kRefill});
}

// A full one earns nothing while it is full, so its next one comes a whole
// refill after it is used.
PROOF(AllowanceTest, StartsToEarnWhenAFullOneIsUsed) {
  uint32_t first = Any32("first");
  int64_t full = int64_t{kRefill} + Any32("extra");
  uint32_t later = Any32("later");
  UsedUp used = UseUp(1, At(first));
  int64_t now = first + full;
  EXPECT_TRUE(used.allowance.Take(used.options, At(now)).has_value());
  EXPECT_TRUE(used.allowance.Take(used.options, At(now + later)).has_value() ==
              (later >= kRefill));
  SOMETIMES(full % kRefill != 0 && later == kRefill);
}

// The clock can be set back: the next one then comes a refill
// after that, and not when the old time is reached again.
PROOF(AllowanceTest, GoesOnWhenTheClockIsSetBack) {
  uint32_t first = Any32("first");
  uint32_t back = Any32("back");
  uint32_t later = Any32("later");
  UsedUp used = UseUp(1, At(first));
  int64_t now = int64_t{first} - back;
  EXPECT_TRUE(used.allowance.Take(used.options, At(now)).has_value() == false);
  EXPECT_TRUE(used.allowance.Take(used.options, At(now + later)).has_value() ==
              (later >= kRefill));
  SOMETIMES(back > kRefill && later == kRefill);
}

}  // namespace
}  // namespace bedrock
