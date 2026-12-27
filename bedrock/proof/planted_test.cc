// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A mistake is planted in a library as the library is built, with its defines.
#include <cstdint>

#include "bedrock/proof/proof_only/defined_step.h"
#include "bedrock/proof/proved_test.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

PROVED_TEST(PlantedTest, ALibraryKeepsItsDefines) {
  uint32_t value = Any32("value");
  EXPECT_EQ(NextOf(value), value + 1);
  SOMETIMES(NextOf(value) == 0);
}

}  // namespace
}  // namespace bedrock
