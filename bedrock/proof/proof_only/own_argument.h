// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A function that changes what it is given by value (by_value_test.cc).
#ifndef BEDROCK_PROOF_PROOF_ONLY_OWN_ARGUMENT_H_
#define BEDROCK_PROOF_PROOF_ONLY_OWN_ARGUMENT_H_

#include <array>
#include <cstddef>
#include <cstdint>

#include "absl/base/nullability.h"

namespace bedrock {

// Too large for registers, so it is handed on in memory.
struct Large {
  static constexpr size_t kValues = 8;
  std::array<uint32_t, kValues> values;
};

// Adds 1 to the first value of `own`, and 2 to `of_caller`, and returns the
// former.
uint32_t ChangeBoth(Large own, uint32_t *absl_nonnull of_caller);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_PROOF_ONLY_OWN_ARGUMENT_H_
