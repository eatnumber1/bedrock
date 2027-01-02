// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Lets a burst of events pass, and then one for each `refill`: a token bucket
// that counts what it held back.
#ifndef BEDROCK_ALLOWANCE_H_
#define BEDROCK_ALLOWANCE_H_

#include <cstdint>
#include <optional>

#include "absl/time/time.h"

namespace bedrock {

struct AllowanceOptions {
  uint32_t burst;         // more than 0
  absl::Duration refill;  // more than 0
};

// How many events may still pass.
class Allowance {
 public:
  explicit Allowance(uint32_t burst) : left_(burst) {}

  // Whether one passes at `now`: then how many were held back before it.
  // Nothing if it is held back. `now` may be before the last call's, for a
  // clock that is set back, and is finite. `options` are the same in each call,
  // so that many allowances can share them.
  std::optional<uint64_t> Take(const AllowanceOptions &options, absl::Time now);

  uint32_t left() const { return left_; }
  uint64_t held_back() const { return held_back_; }

 private:
  // When left_ was last brought up to date. Nothing before the first use.
  std::optional<absl::Time> updated_;
  uint64_t held_back_ = 0;  // since the last one that passed
  uint32_t left_;
};

}  // namespace bedrock

#endif  // BEDROCK_ALLOWANCE_H_
