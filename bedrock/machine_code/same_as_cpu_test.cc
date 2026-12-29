// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// No proof: what the CPU does is no program that a prover could read. Tried
// with SAW 1.5, which has a model of the CPU of its own: it knows neither the
// base of %fs nor a return on another stack.
#include <algorithm>
#include <cstdint>
#include <functional>
#include <random>
#include <span>

#include "absl/status/status_matchers.h"
#include "bedrock/machine_code/glibc_code.h"
#include "bedrock/machine_code/jump_scene.h"
#include "bedrock/machine_code/testonly/real_cpu.h"
#include "bedrock/machine_code/x86_64.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::testing::Eq;

// chosen: any, so that each run has the same values.
constexpr uint64_t kSeed = 1;

TEST(SameAsCpuTest, ASetjmpAndALongjmpTakeTheSameSteps) {
  const GlibcCode &glibc = LinkedGlibc();
  ASSERT_OK_AND_ASSIGN(RealCpu real, RealCpu::Start());
  // The same in each run on purpose, and nothing secret comes of it.
  // NOLINTNEXTLINE(bugprone-random-generator-seed,cert-msc32-c,cert-msc51-cpp)
  std::mt19937_64 random(kSeed);
  auto anything = [&](std::span<uint64_t> words) {
    std::ranges::generate(words, std::ref(random));
  };
  Addresses at = real.addresses();
  // chosen: outside of all, and it is never run.
  constexpr uint64_t kCaller = 0x1000;
  for (uint32_t value : {0U, 1U, 7U, 0x8000'0000U}) {
    Memory memory;
    for (const Region &region : memory.At(at, glibc)) anything(region.words);
    SetUpThread(at, memory);
    memory.here.at(kBelow) = kCaller;
    Cpu cpu;
    cpu.rip = at.program + glibc.setjmp;
    cpu.fs_base = at.thread;
    anything(cpu.registers);
    cpu.At(Register::kRdi) = at.buffer;
    cpu.At(Register::kRsp) = StackPointerIn(at.here);
    EXPECT_THAT(real.RunBoth(glibc, memory, cpu), IsOkAndHolds(Outcome::kLeft));
    EXPECT_THAT(cpu.rip, Eq(kCaller));

    anything(cpu.registers);
    cpu.flags = {};
    cpu.rip = at.program + glibc.longjmp;
    cpu.At(Register::kRdi) = at.buffer;
    cpu.At(Register::kRsi) = random() << kHalfBits | value;
    cpu.At(Register::kRsp) = StackPointerIn(at.there);
    EXPECT_THAT(real.RunBoth(glibc, memory, cpu), IsOkAndHolds(Outcome::kLeft));
    EXPECT_THAT(cpu.rip, Eq(kCaller));
  }
}

}  // namespace
}  // namespace bedrock
