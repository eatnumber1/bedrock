// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// That the code which x86_64_stand_ins_test.cc proves is that of the texts.
//
// No proof, and none tried: it is about what clang made of them, here.
#include "bedrock/equivalence/stand_ins/x86_64_code.h"

#include <array>
#include <cstdint>
#include <span>
#include <tuple>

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
}

}  // namespace
}  // namespace bedrock
