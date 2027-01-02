// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/allowance.h"

#include <cstdint>
#include <optional>
#include <utility>

#include "absl/time/time.h"

namespace bedrock {

std::optional<uint64_t> Allowance::Take(const AllowanceOptions &options,
                                        absl::Time now) {
  if (!updated_.has_value() || now < *updated_) updated_ = now;
  absl::Duration rest;
  int64_t earned = absl::IDivDuration(now - *updated_, options.refill, &rest);
  updated_ = now - rest;
  uint32_t missing = options.burst - left_;
  left_ = std::cmp_less(earned, missing) ? left_ + static_cast<uint32_t>(earned)
                                         : options.burst;
  if (left_ == 0) {
    ++held_back_;
    return std::nullopt;
  }
  // A full allowance starts earning when it is first used.
  if (left_ == options.burst) updated_ = now;
  --left_;
  return std::exchange(held_back_, 0);
}

}  // namespace bedrock
