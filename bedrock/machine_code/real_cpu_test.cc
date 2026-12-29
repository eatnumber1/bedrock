// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// No proof: same_as_cpu_test.cc says what was tried.
#include "bedrock/machine_code/testonly/real_cpu.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "bedrock/machine_code/glibc_code.h"
#include "bedrock/machine_code/jump_scene.h"
#include "bedrock/machine_code/x86_64.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::StatusIs;
using ::testing::HasSubstr;

// chosen: anywhere in the program, at a multiple of 8.
constexpr uint64_t kPlace = 0x1000;

struct Difference {
  std::string name;
  std::vector<uint8_t> model;
  // What the CPU has at the same place, the lowest byte first.
  uint64_t cpu;
  std::string message;
};

class RealCpuTest : public ::testing::TestWithParam<Difference> {};

// The word at the guard's address goes over the code in the memory of the CPU
// alone, so the two run different instructions.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RealCpuTest, FindsWhatTheModelDoesOtherwise) {
  Code code = {.offset = kPlace, .bytes = GetParam().model};
  GlibcCode program = {.code = std::span(&code, 1),
                       .setjmp = 0,
                       .longjmp = 0,
                       .guard_address = kPlace};
  ASSERT_OK_AND_ASSIGN(RealCpu real, RealCpu::Start());
  Addresses at = real.addresses();
  Memory memory;
  memory.guard_address.front() = GetParam().cpu;
  Cpu cpu;
  cpu.rip = at.program + kPlace;
  cpu.fs_base = at.thread;
  cpu.At(Register::kRdi) = at.buffer;
  cpu.At(Register::kRsp) = StackPointerIn(at.here);
  cpu.At(Register::kRcx) = 1;
  EXPECT_THAT(real.RunBoth(program, memory, cpu),
              StatusIs(absl::StatusCode::kInternal,
                       HasSubstr(GetParam().message)));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, RealCpuTest,
    ::testing::ValuesIn(std::vector<Difference>{
        // nop; jmp over one byte
        {"rip", {0x90}, 0x01eb, "rip is"},
        // mov %eax, %esi; mov %ecx, %esi
        {"register", {0x89, 0xc6}, 0xce89, "register 6 is 1, not 0"},
        // cmp %rdx, %rcx; cmp %rcx, %rdx
        {"flags", {0x48, 0x39, 0xd1}, 0xca3948, "the flags are"},
        // mov %rax, (%rdi); mov %rcx, (%rdi)
        {"memory", {0x48, 0x89, 0x07}, 0x0f8948, "the memory at"},
        // nop; hlt, which only the kernel may
        {"fault", {0x90}, 0xf4, "the CPU did not run it"},
    }),
    CaseName());

}  // namespace
}  // namespace bedrock
