// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/proof_only/text_scene.h"

#include <array>
#include <cstdint>
#include <span>

#include "bedrock/machine_code/proof_only/proof_scene.h"
#include "bedrock/machine_code/x86_64.h"
#include "bedrock/proof/proved_test.h"

namespace bedrock {
namespace {

// chosen: more than any of the texts has instructions, with its RET.
constexpr int kStepsOfText = 8;

// Whether the word at `a` and that at `b` share no byte.
bool AreApart(uint64_t a, uint64_t b) {
  return static_cast<bool>(static_cast<int>(b - a >= kWordBytes) &
                           static_cast<int>(a - b >= kWordBytes));
}

}  // namespace

Ran RunText(std::span<const uint8_t> code, uint64_t offset, uint64_t second) {
  uint64_t base = Any64("program");
  uint64_t place = Any64("place");
  uint64_t stack = Any64("stack");
  uint64_t caller = Any64("caller");
  Assume(AreApart(place, stack));
  Assume(caller - base >= code.size());
  std::array word = {Any64("word")};
  std::array returns_to = {caller};
  uint64_t before = word.front();

  Cpu called;
  Anything(called.registers);
  called.rip = base;
  called.At(Register::kRdi) = place + offset;
  called.At(Register::kRsi) = second;
  called.At(Register::kRsp) = stack;
  Cpu cpu = called;
  std::array regions = {Region{.base = place, .words = word},
                        Region{.base = stack, .words = returns_to}};
  Code all = {.offset = 0, .bytes = code};
  Program program = {.base = base, .code = std::span(&all, 1)};
  Outcome outcome = Outcome::kDone;
  for (int i = 0; i < kStepsOfText && outcome == Outcome::kDone; ++i) {
    outcome = Step(program, regions, cpu);
  }
  EXPECT_TRUE(outcome == Outcome::kLeft);
  EXPECT_TRUE(cpu.rip == caller);
  EXPECT_TRUE(returns_to.front() == caller);

  Ran ran = {.third = called.At(Register::kRdx),
             .rax = cpu.At(Register::kRax),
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

}  // namespace bedrock
