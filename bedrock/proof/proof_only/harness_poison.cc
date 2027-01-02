// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What clang makes of undefined code before crux sees it: a constant shift by
// the whole width is poison, and so is what it is given to.
#include <cstdint>
#include <limits>

#include "bedrock/proof/proved_test.h"

namespace bedrock {
namespace {

// Whatever is given, it is at most 1. So no check of the answer can tell, and
// the call itself has to.
[[gnu::noinline]] uint32_t OneBitOf(uint32_t value) {
  return Either("is given") ? value & 1 : 0;
}

uint32_t ShiftedBy(uint32_t places) { return uint32_t{1} << places; }

PROOF(Poison, AnArgument) {
  constexpr uint32_t kWidth = std::numeric_limits<uint32_t>::digits;
  EXPECT_TRUE(OneBitOf(ShiftedBy(kWidth)) <= 1);
}

}  // namespace
}  // namespace bedrock
