// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// That the code which x86_64_stand_ins_test.cc and x86_64_counters_test.cc
// prove is that of the texts.
//
// No proof, and none tried: it is about what clang made of them, here.
#include "bedrock/equivalence/stand_ins/x86_64_code.h"

#include <array>
#include <cstdint>
#include <span>
#include <tuple>

#include "bedrock/equivalence/stand_ins/x86_64_counters_code.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {

// Functions, as the bytes that they are.
extern const decltype(kTestBit) kAssemblyOfTest __asm__(
    "bedrock_assembly_test_bit");
extern const decltype(kTestConstantBit) kConstantOfTestText __asm__(
    "bedrock_constant_test_bit");

template <typename Code>
using WithoutLock = std::array<uint8_t, std::tuple_size_v<Code> - kLockBytes>;

extern const decltype(kSetBit) kTextOfSetBit __asm__(
    "bedrock_assembly_set_bit");
extern const WithoutLock<decltype(kSetBit)> kTextOfSetBitAlone __asm__(
    "bedrock_assembly_set_bit_alone");
extern const decltype(kSetConstantBit) kTextOfSetConstantBit __asm__(
    "bedrock_constant_set_bit");
extern const WithoutLock<decltype(kSetConstantBit)>
    kTextOfSetConstantBitAlone __asm__("bedrock_constant_set_bit_alone");
extern const decltype(kClearBit) kTextOfClearBit __asm__(
    "bedrock_assembly_clear_bit");
extern const WithoutLock<decltype(kClearBit)> kTextOfClearBitAlone __asm__(
    "bedrock_assembly_clear_bit_alone");
extern const decltype(kClearConstantBit) kTextOfClearConstantBit __asm__(
    "bedrock_constant_clear_bit");
extern const WithoutLock<decltype(kClearConstantBit)>
    kTextOfClearConstantBitAlone __asm__("bedrock_constant_clear_bit_alone");

extern const decltype(kOrByte) kTextOfOrByte __asm__(
    "bedrock_assembly_or_byte");
extern const decltype(kOrConstantByte) kTextOfOrConstantByte __asm__(
    "bedrock_constant_or_byte");
extern const decltype(kAndByte) kTextOfAndByte __asm__(
    "bedrock_assembly_and_byte");
extern const decltype(kAndConstantByte) kTextOfAndConstantByte __asm__(
    "bedrock_constant_and_byte");
extern const decltype(kIncrement) kTextOfIncrement __asm__(
    "bedrock_assembly_increment");
extern const decltype(kIncrementLong) kTextOfIncrementLong __asm__(
    "bedrock_assembly_increment_long");
extern const decltype(kDecrement) kTextOfDecrement __asm__(
    "bedrock_assembly_decrement");
extern const decltype(kDecrementTo0) kTextOfDecrementTo0 __asm__(
    "bedrock_assembly_decrement_to_0");
extern const decltype(kAddLong) kTextOfAddLong __asm__(
    "bedrock_assembly_add_long");
extern const decltype(kAddConstantLong) kTextOfAddConstantLong __asm__(
    "bedrock_constant_add_long");
extern const decltype(kAddWideConstantLong) kTextOfAddWideConstantLong __asm__(
    "bedrock_wide_constant_add_long");
extern const decltype(kSubtractLongTo0) kTextOfSubtractLongTo0 __asm__(
    "bedrock_assembly_subtract_long_to_0");
extern const decltype(kSubtractConstantLongTo0)
    kTextOfSubtractConstantLongTo0 __asm__(
        "bedrock_constant_subtract_long_to_0");
extern const decltype(kSubtractWideConstantLongTo0)
    kTextOfSubtractWideConstantLongTo0 __asm__(
        "bedrock_wide_constant_subtract_long_to_0");
extern const decltype(kFetchAdd) kTextOfFetchAdd __asm__(
    "bedrock_assembly_fetch_add");
extern const decltype(kFetchAddLong) kTextOfFetchAddLong __asm__(
    "bedrock_assembly_fetch_add_long");
extern const decltype(kExchange) kTextOfExchange __asm__(
    "bedrock_assembly_exchange");
extern const decltype(kCompareExchange) kTextOfCompareExchange __asm__(
    "bedrock_assembly_compare_exchange");
extern const decltype(kTestAndSetBit) kTextOfTestAndSetBit __asm__(
    "bedrock_assembly_test_and_set_bit");
extern const decltype(kTestAndSetConstantBit)
    kTextOfTestAndSetConstantBit __asm__("bedrock_constant_test_and_set_bit");
extern const decltype(kTestAndClearBit) kTextOfTestAndClearBit __asm__(
    "bedrock_assembly_test_and_clear_bit");
extern const decltype(kTestAndClearConstantBit)
    kTextOfTestAndClearConstantBit __asm__(
        "bedrock_constant_test_and_clear_bit");

namespace {

// Whether `locked` is `code`, and `alone` is all of it but the prefix.
void ExpectBoth(std::span<const uint8_t> code, std::span<const uint8_t> locked,
                std::span<const uint8_t> alone) {
  EXPECT_THAT(locked, testing::ElementsAreArray(code));
  EXPECT_THAT(alone, testing::ElementsAreArray(code.subspan(kLockBytes)));
}

TEST(X8664CodeTest, IsWhatTheTextsAreAssembledTo) {
  EXPECT_THAT(kAssemblyOfTest, testing::ElementsAreArray(kTestBit));
  EXPECT_THAT(kConstantOfTestText, testing::ElementsAreArray(kTestConstantBit));
  ExpectBoth(kSetBit, kTextOfSetBit, kTextOfSetBitAlone);
  ExpectBoth(kSetConstantBit, kTextOfSetConstantBit,
             kTextOfSetConstantBitAlone);
  ExpectBoth(kClearBit, kTextOfClearBit, kTextOfClearBitAlone);
  ExpectBoth(kClearConstantBit, kTextOfClearConstantBit,
             kTextOfClearConstantBitAlone);
  EXPECT_THAT(kTextOfOrByte, testing::ElementsAreArray(kOrByte));
  EXPECT_THAT(kTextOfOrConstantByte,
              testing::ElementsAreArray(kOrConstantByte));
  EXPECT_THAT(kTextOfAndByte, testing::ElementsAreArray(kAndByte));
  EXPECT_THAT(kTextOfAndConstantByte,
              testing::ElementsAreArray(kAndConstantByte));
  EXPECT_THAT(kTextOfIncrement, testing::ElementsAreArray(kIncrement));
  EXPECT_THAT(kTextOfIncrementLong, testing::ElementsAreArray(kIncrementLong));
  EXPECT_THAT(kTextOfDecrement, testing::ElementsAreArray(kDecrement));
  EXPECT_THAT(kTextOfDecrementTo0, testing::ElementsAreArray(kDecrementTo0));
  EXPECT_THAT(kTextOfAddLong, testing::ElementsAreArray(kAddLong));
  EXPECT_THAT(kTextOfAddConstantLong,
              testing::ElementsAreArray(kAddConstantLong));
  EXPECT_THAT(kTextOfAddWideConstantLong,
              testing::ElementsAreArray(kAddWideConstantLong));
  EXPECT_THAT(kTextOfSubtractLongTo0,
              testing::ElementsAreArray(kSubtractLongTo0));
  EXPECT_THAT(kTextOfSubtractConstantLongTo0,
              testing::ElementsAreArray(kSubtractConstantLongTo0));
  EXPECT_THAT(kTextOfSubtractWideConstantLongTo0,
              testing::ElementsAreArray(kSubtractWideConstantLongTo0));
  EXPECT_THAT(kTextOfFetchAdd, testing::ElementsAreArray(kFetchAdd));
  EXPECT_THAT(kTextOfFetchAddLong, testing::ElementsAreArray(kFetchAddLong));
  EXPECT_THAT(kTextOfExchange, testing::ElementsAreArray(kExchange));
  EXPECT_THAT(kTextOfCompareExchange,
              testing::ElementsAreArray(kCompareExchange));
  EXPECT_THAT(kTextOfTestAndSetBit, testing::ElementsAreArray(kTestAndSetBit));
  EXPECT_THAT(kTextOfTestAndSetConstantBit,
              testing::ElementsAreArray(kTestAndSetConstantBit));
  EXPECT_THAT(kTextOfTestAndClearBit,
              testing::ElementsAreArray(kTestAndClearBit));
  EXPECT_THAT(kTextOfTestAndClearConstantBit,
              testing::ElementsAreArray(kTestAndClearConstantBit));
}

}  // namespace
}  // namespace bedrock
