// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// That each stand-in of stand_ins/x86_64.c does what its text does, whatever
// the registers and the memory have.
//
// The model of //bedrock/machine_code runs the machine code. It has one thread,
// so nothing here says that an operation is one step for others.
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

#include "absl/base/nullability.h"
#include "bedrock/equivalence/proof_only/text_scene.h"
#include "bedrock/equivalence/stand_ins/x86_64_code.h"
#include "bedrock/machine_code/proof_only/proof_scene.h"
#include "bedrock/machine_code/x86_64.h"
#include "bedrock/proof/proved_test.h"

extern "C" {
uint8_t bedrock_stand_in_test_bit(const uint64_t *absl_nonnull words,
                                  int64_t bit);
void bedrock_stand_in_set_bit(uint64_t *absl_nonnull words, int64_t bit);
void bedrock_stand_in_set_bit_alone(uint64_t *absl_nonnull words, int64_t bit);
void bedrock_stand_in_clear_bit(uint64_t *absl_nonnull words, int64_t bit);
void bedrock_stand_in_clear_bit_alone(uint64_t *absl_nonnull words,
                                      int64_t bit);
uint8_t bedrock_stand_in_test_and_set_bit(uint64_t *absl_nonnull words,
                                          int64_t bit,
                                          const uint64_t *absl_nonnull same);
uint8_t bedrock_stand_in_test_and_clear_bit(uint64_t *absl_nonnull words,
                                            int64_t bit,
                                            const uint64_t *absl_nonnull same);
}

namespace bedrock {
namespace {

constexpr uint64_t kWordBits = uint64_t{2} * kHalfBits;
// source: Linux, arch/x86/include/asm/bitops.h: "I" is at most this.
constexpr uint32_t kMostConstant = 31;

// chosen: some distance before a word and behind it. A longer array is the same
// arithmetic.
constexpr size_t kArrayWords = 16;

// Runs `code`, a function of an array and of `bit`. The array begins as far
// from the word that has the bit as the number says.
Ran Run(std::span<const uint8_t> code, uint64_t bit) {
  uint64_t distance = static_cast<uint64_t>(static_cast<int64_t>(bit) >>
                                            std::countr_zero(kWordBits));
  return RunText(code, -(distance * kWordBytes), bit);
}

// An array, and a bit that is in it, counted from one of its words on.
struct BitOfArray {
  std::array<uint64_t, kArrayWords> words = {};
  size_t first = 0;
  int64_t bit = 0;
  // The same bit, of the word that has it.
  size_t word = 0;
  int64_t within = 0;
};

BitOfArray AnyBitOfArray() {
  BitOfArray any = {};
  any.first = Any64("first");
  any.bit = static_cast<int64_t>(Any64("bit_of_array"));
  Anything(any.words);
  any.word =
      any.first + static_cast<uint64_t>(any.bit >> std::countr_zero(kWordBits));
  any.within = static_cast<int64_t>(static_cast<uint64_t>(any.bit) % kWordBits);
  Assume(any.first < kArrayWords);
  Assume(any.word < kArrayWords);
  return any;
}

void CheckTestsBit(std::span<const uint8_t> code, uint64_t bit) {
  Ran ran = Run(code, bit);
  EXPECT_TRUE(ran.after == ran.before);
  auto is_set = static_cast<uint8_t>(ran.rax);
  uint8_t expected = bedrock_stand_in_test_bit(
      &ran.before, static_cast<int64_t>(bit % kWordBits));
  EXPECT_TRUE(is_set == expected);
  SOMETIMES(is_set == 1);
}

constexpr auto kSetsBit = [](uint64_t *absl_nonnull words, int64_t bit) {
  bedrock_stand_in_set_bit(words, bit);
};
constexpr auto kSetsBitAlone = [](uint64_t *absl_nonnull words, int64_t bit) {
  bedrock_stand_in_set_bit_alone(words, bit);
};
constexpr auto kClearsBit = [](uint64_t *absl_nonnull words, int64_t bit) {
  bedrock_stand_in_clear_bit(words, bit);
};
constexpr auto kClearsBitAlone = [](uint64_t *absl_nonnull words, int64_t bit) {
  bedrock_stand_in_clear_bit_alone(words, bit);
};

// The same of a text that changes the bit, and gives back nothing.
template <typename StandIn>
void CheckChangesBit(std::span<const uint8_t> code, uint64_t bit,
                     StandIn stand_in) {
  Ran ran = Run(code, bit);
  EXPECT_TRUE(ran.keeps_rax);
  uint64_t by_c = ran.before;
  stand_in(&by_c, static_cast<int64_t>(bit % kWordBits));
  EXPECT_TRUE(ran.after == by_c);
  SOMETIMES(ran.after != ran.before);
}

// C has to come to another word as a text does with a number in a register, and
// tell the same of it.
template <typename StandIn>
void CheckComesToTheWord(StandIn stand_in) {
  BitOfArray any = AnyBitOfArray();
  std::array from_first = any.words;
  uint8_t told = stand_in(&from_first.at(any.first), any.bit);
  std::array from_word = any.words;
  uint8_t told_of_word = stand_in(&from_word.at(any.word), any.within);
  EXPECT_TRUE(Same(from_first, from_word));
  EXPECT_TRUE(told == told_of_word);
}

template <typename StandIn>
void CheckChangesAnyBit(std::span<const uint8_t> code, StandIn stand_in) {
  CheckChangesBit(code, Any64("bit"), stand_in);
  CheckComesToTheWord([=](uint64_t *absl_nonnull words, int64_t bit) {
    stand_in(words, bit);
    return uint8_t{0};
  });
}

// The form with a number in the code, which has it in `constant`.
template <typename Constant, typename StandIn>
void CheckChangesConstantBit(Constant constant, size_t lock, StandIn stand_in) {
  uint32_t bit = Any32UpTo("number", kMostConstant);
  constant.at(kConstantOfChange) = static_cast<uint8_t>(bit);
  CheckChangesBit(std::span(constant).subspan(lock), bit, stand_in);
}

// The same of a text that tells whether the bit was set.
template <typename StandIn>
void CheckTellsAndChangesBit(std::span<const uint8_t> code, uint64_t bit,
                             StandIn stand_in) {
  Ran ran = Run(code, bit);
  uint64_t by_c = ran.before;
  uint8_t was_set = stand_in(&by_c, static_cast<int64_t>(bit % kWordBits));
  EXPECT_TRUE(ran.after == by_c);
  EXPECT_TRUE(static_cast<uint8_t>(ran.rax) == was_set);
  SOMETIMES(ran.after != ran.before);
  SOMETIMES(was_set == 1);
}

// Both forms of it.
template <typename Code, typename Constant, typename StandIn>
void CheckTellsAndChangesAnyBit(const Code &code, Constant constant,
                                StandIn stand_in) {
  CheckTellsAndChangesBit(code, Any64("bit"), stand_in);
  CheckComesToTheWord(stand_in);
  uint32_t number = Any32UpTo("number", kMostConstant);
  constant.at(kConstantOfChange) = static_cast<uint8_t>(number);
  CheckTellsAndChangesBit(constant, number, stand_in);
}

PROOF(X8664StandInsTest, TestsABit) {
  uint64_t bit = Any64("bit");
  CheckTestsBit(kTestBit, bit);
  SOMETIMES(static_cast<int64_t>(bit) < 0);
  // C comes to the word of a bit the same way.
  BitOfArray any = AnyBitOfArray();
  uint8_t from_first =
      bedrock_stand_in_test_bit(&any.words.at(any.first), any.bit);
  uint8_t from_word =
      bedrock_stand_in_test_bit(&any.words.at(any.word), any.within);
  EXPECT_TRUE(from_first == from_word);

  std::array constant = kTestConstantBit;
  uint32_t number = Any32UpTo("number", kMostConstant);
  constant.at(kConstantOfTest) = static_cast<uint8_t>(number);
  CheckTestsBit(constant, number);
}

PROOF(X8664StandInsTest, SetsABit) {
  CheckChangesAnyBit(kSetBit, kSetsBit);
  CheckChangesConstantBit(kSetConstantBit, 0, kSetsBit);
}

PROOF(X8664StandInsTest, SetsABitAlone) {
  CheckChangesAnyBit(std::span(kSetBit).subspan(kLockBytes), kSetsBitAlone);
  CheckChangesConstantBit(kSetConstantBit, kLockBytes, kSetsBitAlone);
}

PROOF(X8664StandInsTest, ClearsABit) {
  CheckChangesAnyBit(kClearBit, kClearsBit);
  CheckChangesConstantBit(kClearConstantBit, 0, kClearsBit);
}

PROOF(X8664StandInsTest, ClearsABitAlone) {
  CheckChangesAnyBit(std::span(kClearBit).subspan(kLockBytes), kClearsBitAlone);
  CheckChangesConstantBit(kClearConstantBit, kLockBytes, kClearsBitAlone);
}

PROOF(X8664StandInsTest, TestsAndSetsABit) {
  CheckTellsAndChangesAnyBit(kTestAndSetBit, kTestAndSetConstantBit,
                             [](uint64_t *absl_nonnull words, int64_t bit) {
                               return bedrock_stand_in_test_and_set_bit(
                                   words, bit, words);
                             });
}

PROOF(X8664StandInsTest, TestsAndClearsABit) {
  CheckTellsAndChangesAnyBit(kTestAndClearBit, kTestAndClearConstantBit,
                             [](uint64_t *absl_nonnull words, int64_t bit) {
                               return bedrock_stand_in_test_and_clear_bit(
                                   words, bit, words);
                             });
}

}  // namespace
}  // namespace bedrock
