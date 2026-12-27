// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A function that is given a struct by value has a copy of its own, in a proof
// as on the machine (by_value.h).
#include <cstdint>

#include "bedrock/proof/proof_only/own_argument.h"
#include "bedrock/proof/proved_test.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

PROVED_TEST(ByValueTest, ACopyIsTheFunctionsOwn) {
  uint32_t value = Any32("value");
  Large large{.values = {value}};
  uint32_t changed = ChangeBoth(large, large.values.data());
  EXPECT_EQ(changed, value + 1);
  EXPECT_EQ(large.values[0], value + 2);
  SOMETIMES(changed == 0);
}

}  // namespace
}  // namespace bedrock
