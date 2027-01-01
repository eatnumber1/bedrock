// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What is known of the bits of two numbers gives what is known of a number that
// is made of them, for all numbers.
#include "bedrock/equivalence/known_bits.h"

#include <cstdint>

#include "bedrock/proof/proved_test.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

// source: the most bits that a number of term.h has.
constexpr int kLongest = 64;

// Something that is true of `number`, whatever it says and leaves out.
KnownBits Some(uint64_t number, uint64_t old) {
  return {.zeros = ~number & Any64("which zeros are known"),
          .ones = number & Any64("which ones are known"),
          .kept = ~(number ^ old) & Any64("which others are known")};
}
bool IsTrueOf(const KnownBits &bits, uint64_t number, uint64_t old) {
  return ((bits.zeros & number) | (bits.ones & ~number) |
          (bits.kept & (number ^ old))) == 0;
}

PROVED_TEST(KnownBitsTest, AreThoseOfTheNumber) {
  uint64_t old = Any64("old");
  uint64_t x = Any64("x");
  uint64_t y = Any64("y");
  KnownBits a = Some(x, old);
  KnownBits b = Some(y, old);
  EXPECT_TRUE(IsTrueOf(BitsOfAnd(a, b), x & y, old));
  EXPECT_TRUE(IsTrueOf(BitsOfOr(a, b), x | y, old));
  EXPECT_TRUE(IsTrueOf(BitsOfXor(a, b), x ^ y, old));
  EXPECT_TRUE(IsTrueOf(BitsOfEither(a, b), x, old));
  EXPECT_TRUE(IsTrueOf(BitsOfEither(a, b), y, old));
  int by = static_cast<int>(Any32UpTo("by", kLongest - 1));
  EXPECT_TRUE(IsTrueOf(BitsShiftedUp(a, by), x << by, old << by));
  EXPECT_TRUE(IsTrueOf(BitsShiftedDown(a, by), x >> by, old >> by));
  SOMETIMES(a.kept != 0 && b.zeros != 0);
  SOMETIMES(by > 0);
}

}  // namespace
}  // namespace bedrock
