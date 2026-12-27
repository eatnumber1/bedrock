// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A test that is a proof as well: gtest runs the PROVED_TEST on a grid of
// values, and crux-llvm for every pair.
#include "examples/midpoint.h"

#include <cstdint>

#include "bedrock/proof/proved_test.h"
#include "gtest/gtest.h"

namespace examples {
namespace {

PROVED_TEST(MidpointTest, LiesHalfwayBetweenAnyTwo) {
  uint32_t a = bedrock::Any32("a");
  uint32_t b = bedrock::Any32("b");
  Range range = InOrder(a, b);
  EXPECT_TRUE(range.low <= range.high);
  uint32_t middle = Midpoint(range);
  EXPECT_TRUE(range.low <= middle && middle <= range.high);
  uint32_t below = middle - range.low;
  uint32_t above = range.high - middle;
  EXPECT_TRUE(above == below || above == below + 1);
  SOMETIMES(above == below);
  SOMETIMES(above != below);
}

TEST(MidpointTest, OfOneAndFourIsTwo) {
  EXPECT_EQ(Midpoint({.low = 1, .high = 4}), 2U);
}

}  // namespace
}  // namespace examples
