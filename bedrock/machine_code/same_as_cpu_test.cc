// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// No proof: what the CPU does is no program that a prover could read. Tried
// with SAW 1.5, which has a model of the CPU of its own: it knows neither the
// base of %fs nor a return on another stack.
// include-cleaner looks for the SIG* macros in <signal.h>, not <csignal>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros' header
#include <signal.h>

#include <algorithm>
#include <cstddef>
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

// The bits of x87's control word and of MXCSR that are the rounding.
constexpr uint32_t kX87Rounding = 0x0c00;
constexpr uint32_t kMxcsrRounding = 0x6000;

// The words of an environment of x87, but for its end.
constexpr size_t kEnvironmentWords = sizeof(X87) / kWordBytes;
// Behind the signal mask, a ucontext_t has room for more signals, which no
// function here uses.
constexpr size_t kUnused = kSignalMask + 1;

// What setcontext loads from memory, the getcontext of the next round stores:
// so the two compare the signal mask and the control words too.
TEST(SameAsCpuTest, AContextTakesTheSameSteps) {
  const GlibcCode &glibc = LinkedGlibc();
  ASSERT_OK_AND_ASSIGN(RealCpu real, RealCpu::Start());
  // The same in each run on purpose, and nothing secret comes of it.
  // NOLINTNEXTLINE(bugprone-random-generator-seed,cert-msc32-c,cert-msc51-cpp)
  std::mt19937_64 random(kSeed);
  auto anything = [&](std::span<uint64_t> words) {
    std::ranges::generate(words, std::ref(random));
  };
  Addresses at = real.addresses();
  // chosen: outside of all, and neither is ever run.
  constexpr uint64_t kCaller = 0x1000;
  constexpr uint64_t kFunction = 0x2000;
  Cpu cpu;
  cpu.fs_base = at.thread;
  Memory memory;
  auto run = [&](uint64_t function) {
    cpu.flags = {};
    cpu.rip = at.program + function;
    cpu.At(Register::kRdi) = at.buffer;
    cpu.At(Register::kRsp) = StackPointerIn(at.here);
    memory.here.at(kBelow) = kCaller;
    return real.RunBoth(glibc, memory, cpu);
  };
  // chosen: enough for each of the two controls to change and change back.
  constexpr int kRounds = 4;
  for (int i = 0; i < kRounds; ++i) {
    for (const Region &region : memory.At(at, glibc)) anything(region.words);
    SetUpThread(at, memory);
    anything(cpu.registers);
    ASSERT_THAT(run(glibc.getcontext), IsOkAndHolds(Outcome::kLeft));
    EXPECT_THAT(cpu.rip, Eq(kCaller));

    // glibc stores MXCSR over the end of the environment, which the CPU then
    // loads, and may lose or not (X87). So load one with nothing there.
    std::span<uint64_t> buffer = memory.buffer;
    std::ranges::copy(buffer.subspan(kEnvironment, kEnvironmentWords),
                      buffer.subspan(kUnused).begin());
    memory.buffer.at(kUnused) ^= kX87Rounding;
    memory.buffer.at(kUnused + kEnvironmentWords) = 0;
    memory.buffer.at(kEnvironmentAddress) = at.buffer + (kUnused * kWordBytes);
    memory.buffer.at(kMxcsr) ^= kMxcsrRounding;
    // Without SIGTRAP, which the child needs.
    memory.buffer.at(kSignalMask) = random() & ~MaskOf(SIGTRAP);
    SetUpContext(at, sizeof(Stack), /*link=*/random(), memory);
    anything(cpu.registers);
    SetUpMakecontext(at, kFunction, /*argument=*/random(), cpu);
    ASSERT_THAT(run(glibc.makecontext), IsOkAndHolds(Outcome::kLeft));
    EXPECT_THAT(cpu.rip, Eq(kCaller));

    anything(cpu.registers);
    ASSERT_THAT(run(glibc.setcontext), IsOkAndHolds(Outcome::kLeft));
    EXPECT_THAT(cpu.rip, Eq(kFunction));
  }
}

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
