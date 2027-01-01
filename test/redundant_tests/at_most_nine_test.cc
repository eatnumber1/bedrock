// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// It leaves out what a small value gives, so that it misses a mistake.
#include "test/redundant_tests/at_most_nine.h"

#include <cstdint>

#include "bedrock/proof/proved_test.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

PROVED_TEST(AtMostNineTest, NothingIsMore) {
  uint32_t value = Any32("value");
  EXPECT_TRUE(AtMostNine(value) <= 9);
  SOMETIMES(AtMostNine(value) == 9);
}

}  // namespace
}  // namespace bedrock
