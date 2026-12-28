// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The numbers of few bits that terms are simplified with, for every number and
// every width.
#include <cstdint>

#include "bedrock/equivalence/term.h"
#include "bedrock/proof/proved_test.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

// source: the most bits that a number of term.h has.
constexpr int kLongest = 64;

PROVED_TEST(NumbersTest, OfFewBitsKeepTheirValue) {
  uint64_t value = Any64("value");
  int width =
      static_cast<int>(Any32UpTo("less than the width", kLongest - 1)) + 1;
  uint64_t bits = Bits(value, width);
  int64_t is_signed = SignedBits(value, width);
  bool is_whole = width == kLongest;
  EXPECT_TRUE(bits <= MostOf(width));
  bool has_low_bits =
      is_whole ? bits == value : ((value - bits) << (kLongest - width)) == 0;
  EXPECT_TRUE(has_low_bits);
  EXPECT_TRUE(Bits(static_cast<uint64_t>(is_signed), width) == bits);
  int64_t half = static_cast<int64_t>(MostOf(width) >> 1);
  EXPECT_TRUE(-half - 1 <= is_signed && is_signed <= half);
  SOMETIMES(is_whole);
  SOMETIMES(!is_whole && is_signed < 0);
  SOMETIMES(!is_whole && is_signed > 0);
}

}  // namespace
}  // namespace bedrock
