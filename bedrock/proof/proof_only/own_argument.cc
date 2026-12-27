// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/proof_only/own_argument.h"

#include <cstdint>

#include "absl/base/nullability.h"

namespace bedrock {

uint32_t ChangeBoth(Large own, uint32_t *absl_nonnull of_caller) {
  // Volatile: else the compiler, which knows that they are two, writes none of
  // the first.
  volatile uint32_t &first = own.values[0];
  first = first + 1;
  *of_caller += 2;
  return first;
}

}  // namespace bedrock
