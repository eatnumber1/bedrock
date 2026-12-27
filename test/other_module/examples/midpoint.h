// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef EXAMPLES_MIDPOINT_H_
#define EXAMPLES_MIDPOINT_H_

#include <cstdint>

namespace examples {

struct Range {
  uint32_t low;
  uint32_t high;
};

inline Range InOrder(uint32_t a, uint32_t b) {
  return a <= b ? Range{.low = a, .high = b} : Range{.low = b, .high = a};
}

// Halfway between two that are in order, the lower of two such.
uint32_t Midpoint(Range range);

}  // namespace examples

#endif  // EXAMPLES_MIDPOINT_H_
