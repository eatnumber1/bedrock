// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Proves by crux-llvm that Midpoint lies between its arguments, for every pair.
#include <cstdint>

#include "bedrock/proof/crucible.h"

namespace {

uint32_t Midpoint(uint32_t low, uint32_t high) {
#ifdef PLANT_OVERFLOW
  return (low + high) / 2;
#else
  return low + ((high - low) / 2);
#endif
}

}  // namespace

int main() {
  auto low = static_cast<uint32_t>(bedrock::CrucibleInt64("low"));
  auto high = static_cast<uint32_t>(bedrock::CrucibleInt64("high"));
  bedrock::CrucibleAssume(low <= high ? 1 : 0, __FILE__, __LINE__);
  uint32_t middle = Midpoint(low, high);
  bedrock::CrucibleAssert(low <= middle && middle <= high ? 1 : 0, "midpoint",
                          __LINE__);
  return 0;
}
