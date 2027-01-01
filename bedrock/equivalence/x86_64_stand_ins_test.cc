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
}

namespace bedrock {
namespace {

constexpr uint64_t kWordBits = uint64_t{2} * kHalfBits;
// source: Linux, arch/x86/include/asm/bitops.h: "I" is at most this.
constexpr uint32_t kMostConstant = 31;

// chosen: more than any of the texts has instructions, with its RET.
constexpr int kMostSteps = 8;
// chosen: some distance before a word and behind it. A longer array is the same
// arithmetic.
constexpr size_t kArrayWords = 16;

// Whether the word at `a` and that at `b` share no byte.
bool AreApart(uint64_t a, uint64_t b) {
  return static_cast<bool>(static_cast<int>(b - a >= kWordBytes) &
                           static_cast<int>(a - b >= kWordBytes));
}

// What a function of `words` and `bit` did.
struct Ran {
  uint64_t rax = 0;
  bool keeps_rax = false;
  // The word that has the bit.
  uint64_t before = 0;
  uint64_t after = 0;
};

// Runs `code`, such a function, on any machine, with `words` any distance from
// the word that has the bit. There is no other memory than that word and the
// return address, so what comes to any other is red. It returns, and changes no
// register but %rax, and not the return address.
Ran Run(std::span<const uint8_t> code, uint64_t bit) {
  uint64_t base = Any64("program");
  uint64_t place = Any64("place");
  uint64_t stack = Any64("stack");
  uint64_t caller = Any64("caller");
  Assume(AreApart(place, stack));
  Assume(caller - base >= code.size());
  std::array word = {Any64("word")};
  std::array returns_to = {caller};
  uint64_t before = word.front();
  uint64_t distance = static_cast<uint64_t>(static_cast<int64_t>(bit) >>
                                            std::countr_zero(kWordBits));

  Cpu called;
  Anything(called.registers);
  called.rip = base;
  called.At(Register::kRdi) = place - (distance * kWordBytes);
  called.At(Register::kRsi) = bit;
  called.At(Register::kRsp) = stack;
  Cpu cpu = called;
  std::array regions = {Region{.base = place, .words = word},
                        Region{.base = stack, .words = returns_to}};
  Code all = {.offset = 0, .bytes = code};
  Program program = {.base = base, .code = std::span(&all, 1)};
  Outcome outcome = Outcome::kDone;
  for (int i = 0; i < kMostSteps && outcome == Outcome::kDone; ++i) {
    outcome = Step(program, regions, cpu);
  }
  EXPECT_TRUE(outcome == Outcome::kLeft);
  EXPECT_TRUE(cpu.rip == caller);
  EXPECT_TRUE(returns_to.front() == caller);

  Ran ran = {.rax = cpu.At(Register::kRax),
             .keeps_rax = cpu.At(Register::kRax) == called.At(Register::kRax),
             .before = before,
             .after = word.front()};
  uint64_t returned = called.At(Register::kRsp) + kWordBytes;
  EXPECT_TRUE(cpu.At(Register::kRsp) == returned);
  cpu.At(Register::kRax) = called.At(Register::kRax);
  cpu.At(Register::kRsp) = called.At(Register::kRsp);
  EXPECT_TRUE(Same(cpu.registers, called.registers));
  return ran;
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

// Of a number in a register, so C has to come to another word as the text does.
template <typename StandIn>
void CheckChangesAnyBit(std::span<const uint8_t> code, StandIn stand_in) {
  CheckChangesBit(code, Any64("bit"), stand_in);
  BitOfArray any = AnyBitOfArray();
  std::array from_first = any.words;
  stand_in(&from_first.at(any.first), any.bit);
  std::array from_word = any.words;
  stand_in(&from_word.at(any.word), any.within);
  EXPECT_TRUE(Same(from_first, from_word));
}

// The form with a number in the code, which has it in `constant`.
template <typename Constant, typename StandIn>
void CheckChangesConstantBit(Constant constant, size_t lock, StandIn stand_in) {
  uint32_t bit = Any32UpTo("number", kMostConstant);
  constant.at(kConstantOfChange) = static_cast<uint8_t>(bit);
  CheckChangesBit(std::span(constant).subspan(lock), bit, stand_in);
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

}  // namespace
}  // namespace bedrock
