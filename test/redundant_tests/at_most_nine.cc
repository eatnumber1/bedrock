// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/redundant_tests/at_most_nine.h"

#include <cstdint>

namespace bedrock {

uint32_t AtMostNine(uint32_t value) {
  if (value > 9) return 9;
  return value;
}

}  // namespace bedrock
