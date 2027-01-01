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
#include "bedrock/machine_code/glibc_code.h"
#include "bedrock/machine_code/jump_scene.h"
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

// What a function of `words` and `bit` did.
struct Ran {
  size_t word = 0;   // of the memory: the one that has the bit
  size_t first = 0;  // that `words` is, if it is in the memory at all
  uint64_t rax = 0;
  bool keeps_rax = false;
  Memory before;
  Memory after;
};

// Runs `code`, such a function, on any machine. The word that has the bit is
// anywhere in memory, and `words` any distance from it. It returns, and changes
// no register but %rax, and nothing on the stack.
Ran Run(std::span<const uint8_t> code, uint64_t bit) {
  Addresses at = AnyAddresses();
  Memory memory;
  Anything(memory.buffer);
  Anything(memory.here);
  uint64_t caller = memory.here.at(kBelow);
  Assume(IsOutside(at, caller));
  size_t word = Any32UpTo("word", memory.buffer.size() - 1);
  uint64_t distance = static_cast<uint64_t>(static_cast<int64_t>(bit) >>
                                            std::countr_zero(kWordBits));

  Cpu called;
  Anything(called.registers);
  called.rip = at.program;
  called.At(Register::kRdi) = at.buffer + ((word - distance) * kWordBytes);
  called.At(Register::kRsi) = bit;
  called.At(Register::kRsp) = StackPointerIn(at.here);
  Cpu cpu = called;
  Memory before = memory;
  Code all = {.offset = 0, .bytes = code};
  GlibcCode program = {.code = std::span(&all, 1), .setjmp = 0, .longjmp = 0};
  Outcome outcome = RunUntilReturn(program, at, memory, cpu);
  EXPECT_TRUE(outcome == Outcome::kLeft);
  EXPECT_TRUE(cpu.rip == caller);

  Ran ran = {.word = word,
             .first = word - distance,
             .rax = cpu.At(Register::kRax),
             .keeps_rax = cpu.At(Register::kRax) == called.At(Register::kRax),
             .before = before,
             .after = memory};
  uint64_t returned = called.At(Register::kRsp) + kWordBytes;
  EXPECT_TRUE(cpu.At(Register::kRsp) == returned);
  cpu.At(Register::kRax) = called.At(Register::kRax);
  cpu.At(Register::kRsp) = called.At(Register::kRsp);
  EXPECT_TRUE(Same(cpu.registers, called.registers));
  EXPECT_TRUE(Same(memory.here, before.here));
  return ran;
}

void CheckTestsBit(std::span<const uint8_t> code, uint64_t bit) {
  Ran ran = Run(code, bit);
  EXPECT_TRUE(Same(ran.after.buffer, ran.before.buffer));
  auto is_set = static_cast<uint8_t>(ran.rax);
  uint8_t expected = bedrock_stand_in_test_bit(
      &ran.before.buffer.at(ran.word), static_cast<int64_t>(bit % kWordBits));
  EXPECT_TRUE(is_set == expected);
  SOMETIMES(is_set == 1);

  // C comes to the word the same way, as far as an array goes.
  Assume(ran.first < ran.before.buffer.size());
  uint8_t of_array = bedrock_stand_in_test_bit(&ran.before.buffer.at(ran.first),
                                               static_cast<int64_t>(bit));
  EXPECT_TRUE(is_set == of_array);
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
  Memory by_c = ran.before;
  stand_in(&by_c.buffer.at(ran.word), static_cast<int64_t>(bit % kWordBits));
  EXPECT_TRUE(Same(ran.after.buffer, by_c.buffer));
  SOMETIMES(!Same(ran.after.buffer, ran.before.buffer));

  Assume(ran.first < ran.before.buffer.size());
  Memory of_array = ran.before;
  stand_in(&of_array.buffer.at(ran.first), static_cast<int64_t>(bit));
  EXPECT_TRUE(Same(ran.after.buffer, of_array.buffer));
}

// The form with a number in the code, which has it in `constant`.
template <typename Constant, typename StandIn>
void CheckChangesConstantBit(Constant constant, size_t lock, StandIn stand_in) {
  uint32_t bit = Any32UpTo("bit", kMostConstant);
  constant.at(kConstantOfChange) = static_cast<uint8_t>(bit);
  CheckChangesBit(std::span(constant).subspan(lock), bit, stand_in);
}

PROOF(X8664StandInsTest, TestsABitInARegister) {
  uint64_t bit = Any64("bit");
  CheckTestsBit(kTestBit, bit);
  SOMETIMES(static_cast<int64_t>(bit) < 0);
}

PROOF(X8664StandInsTest, TestsAConstantBit) {
  std::array code = kTestConstantBit;
  uint32_t bit = Any32UpTo("bit", kMostConstant);
  code.at(kConstantOfTest) = static_cast<uint8_t>(bit);
  CheckTestsBit(code, bit);
}

PROOF(X8664StandInsTest, SetsABit) {
  CheckChangesBit(kSetBit, Any64("bit"), kSetsBit);
}

PROOF(X8664StandInsTest, SetsAConstantBit) {
  CheckChangesConstantBit(kSetConstantBit, 0, kSetsBit);
}

PROOF(X8664StandInsTest, SetsABitAlone) {
  CheckChangesBit(std::span(kSetBit).subspan(kLockBytes), Any64("bit"),
                  kSetsBitAlone);
}

PROOF(X8664StandInsTest, SetsAConstantBitAlone) {
  CheckChangesConstantBit(kSetConstantBit, kLockBytes, kSetsBitAlone);
}

PROOF(X8664StandInsTest, ClearsABit) {
  CheckChangesBit(kClearBit, Any64("bit"), kClearsBit);
}

PROOF(X8664StandInsTest, ClearsAConstantBit) {
  CheckChangesConstantBit(kClearConstantBit, 0, kClearsBit);
}

PROOF(X8664StandInsTest, ClearsABitAlone) {
  CheckChangesBit(std::span(kClearBit).subspan(kLockBytes), Any64("bit"),
                  kClearsBitAlone);
}

PROOF(X8664StandInsTest, ClearsAConstantBitAlone) {
  CheckChangesConstantBit(kClearConstantBit, kLockBytes, kClearsBitAlone);
}

}  // namespace
}  // namespace bedrock
