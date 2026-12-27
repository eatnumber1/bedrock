// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "examples/midpoint.h"

#include <cstdint>

namespace examples {

uint32_t Midpoint(Range range) {
  return range.low + ((range.high - range.low) / 2);
}

}  // namespace examples
