// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include <csetjmp>
#include <cstddef>
#include <cstdint>

#include "bedrock/machine_code/glibc_code.h"
#include "bedrock/machine_code/jump_scene.h"
#include "bedrock/machine_code/proof_only/proof_scene.h"
#include "bedrock/machine_code/x86_64.h"
#include "bedrock/proof/proved_test.h"

namespace bedrock {
namespace {

// A longjmp on the stack `there` goes on after the setjmp that a frame of the
// stack `here` made, whatever ran in between, as long as that frame lives. It
// proves the machine code of the C library that is linked.
//
// Taken for granted: the thread has no shadow stack and no handler of
// _pthread_cleanup_push (SetUpThread); the pointer guard does not change; no
// signal handler changes what is here; and x86_64.cc does as the CPU does,
// which same_as_cpu_test.cc compares.
PROOF(SetjmpTest, ALongjmpComesBackFromAnotherStack) {
  const GlibcCode &glibc = LinkedGlibc();
  Addresses at = AnyAddresses();
  Memory memory;
  Anything(memory.buffer);
  Anything(memory.here);
  Anything(memory.there);
  Anything(memory.thread);
  Anything(memory.guard);
  SetUpThread(at, memory);

  // The call of setjmp(buffer), which returns to a caller anywhere.
  uint64_t caller = memory.here.at(kBelow);
  Assume(IsOutside(at, caller));
  Cpu called;
  Anything(called.registers);
  called.rip = at.program + glibc.setjmp;
  called.fs_base = at.thread;
  called.At(Register::kRdi) = at.buffer;
  called.At(Register::kRsp) = StackPointerIn(at.here);
  Cpu cpu = called;
  Memory before = memory;
  Outcome outcome = RunUntilReturn(glibc, at, memory, cpu);
  EXPECT_TRUE(outcome == Outcome::kLeft);
  EXPECT_TRUE(cpu.rip == caller);
  EXPECT_TRUE(static_cast<uint32_t>(cpu.At(Register::kRax)) == 0);
  uint64_t stack_pointer = called.At(Register::kRsp) + kWordBytes;
  EXPECT_TRUE(cpu.At(Register::kRsp) == stack_pointer);
  EXPECT_TRUE(SameKept(cpu, called));
  EXPECT_TRUE(Same(memory.here, before.here, kBelow));
  EXPECT_TRUE(
      Same(memory.buffer, before.buffer, sizeof(std::jmp_buf) / kWordBytes));
  EXPECT_TRUE(Same(memory.there, before.there));
  EXPECT_TRUE(Same(memory.thread, before.thread));
  EXPECT_TRUE(Same(memory.guard, before.guard));
  EXPECT_TRUE(Same(memory.guard_address, before.guard_address));

  // Anything runs: the frame of the caller may change, and all below it.
  Anything(memory.here);
  Anything(memory.there);
  uint64_t guard = memory.thread.at(kGuard);
  Anything(memory.thread);
  memory.thread.at(kGuard) = guard;
  SetUpThread(at, memory);

  // Then longjmp(buffer, value).
  Assume(IsOutside(at, memory.there.at(kBelow)));
  Anything(cpu.registers);
  uint32_t value = Any32("value");
  cpu.flags = {};
  cpu.rip = at.program + glibc.longjmp;
  cpu.At(Register::kRdi) = at.buffer;
  cpu.At(Register::kRsi) = Any64("above") << kHalfBits | value;
  cpu.At(Register::kRsp) = StackPointerIn(at.there);
  before = memory;
  outcome = RunUntilReturn(glibc, at, memory, cpu);
  EXPECT_TRUE(outcome == Outcome::kLeft);
  EXPECT_TRUE(cpu.rip == caller);
  uint32_t returned = value == 0 ? 1 : value;
  EXPECT_TRUE(static_cast<uint32_t>(cpu.At(Register::kRax)) == returned);
  EXPECT_TRUE(cpu.At(Register::kRsp) == stack_pointer);
  EXPECT_TRUE(SameKept(cpu, called));
  EXPECT_TRUE(Same(memory.here, before.here));
  EXPECT_TRUE(Same(memory.there, before.there, kBelow));
  EXPECT_TRUE(Same(memory.thread, before.thread));
  EXPECT_TRUE(Same(memory.guard, before.guard));
  EXPECT_TRUE(Same(memory.guard_address, before.guard_address));
  EXPECT_TRUE(Same(memory.buffer, before.buffer));
  SOMETIMES(value == 0);
  SOMETIMES(value == 2);
}

}  // namespace
}  // namespace bedrock
