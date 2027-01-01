// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// That the code which x86_64_stand_ins_test.cc proves is that of the texts.
//
// No proof, and none tried: it is about what clang made of them, here.
#include "bedrock/equivalence/stand_ins/x86_64_code.h"

#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {

// Functions, as the bytes that they are.
extern const decltype(kTestBit) kAssemblyOfTest __asm__(
    "bedrock_assembly_test_bit");
extern const decltype(kTestConstantBit) kConstantOfTestText __asm__(
    "bedrock_constant_test_bit");

namespace {

TEST(X8664CodeTest, IsWhatTheTextsAreAssembledTo) {
  EXPECT_THAT(kAssemblyOfTest, testing::ElementsAreArray(kTestBit));
  EXPECT_THAT(kConstantOfTestText, testing::ElementsAreArray(kTestConstantBit));
}

}  // namespace
}  // namespace bedrock
