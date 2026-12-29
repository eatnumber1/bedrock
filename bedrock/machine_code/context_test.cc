// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include <cstddef>
#include <cstdint>

#include "bedrock/machine_code/glibc_code.h"
#include "bedrock/machine_code/jump_scene.h"
#include "bedrock/machine_code/proof_only/proof_scene.h"
#include "bedrock/machine_code/x86_64.h"
#include "bedrock/proof/proved_test.h"

namespace bedrock {
namespace {

// The words at the end of a new stack that its function does not have: the
// address to return to, the context that follows, and one to align them.
constexpr uint64_t kTaken = 3 * kWordBytes;
// The first of these, as a word of the stack.
constexpr size_t kFirstTaken = kBelow + kAbove - (kTaken / kWordBytes);
// Of the stack pointer (System V ABI for AMD64, 3.2.2).
constexpr uint64_t kStackAlignment = 16;

// A call on the stack `here` of the function at `place`, which returns to a
// caller anywhere. The answer is that caller.
uint64_t SetUpCall(const Addresses &at, uint64_t place, const Memory &memory,
                   Cpu &cpu) {
  uint64_t caller = memory.here.at(kBelow);
  Assume(IsOutside(at, caller));
  cpu.flags = {};
  cpu.rip = at.program + place;
  cpu.At(Register::kRdi) = at.buffer;
  cpu.At(Register::kRsp) = StackPointerIn(at.here);
  return caller;
}

// The low half of the first word is x87's control word.
uint32_t X87Control(const Cpu &cpu) {
  return static_cast<uint32_t>(static_cast<uint16_t>(cpu.x87.front()));
}

// The state that is in no register and no memory.
void AnyControls(Cpu &cpu) {
  for (uint32_t &half : cpu.x87) half = Any32("x87");
  cpu.mxcsr = Any32("mxcsr");
  Assume(cpu.mxcsr <= kMxcsrBits);  // README.md
  cpu.signal_mask = Any64("signal mask");
  Assume((cpu.signal_mask & kNeverBlocked) == 0);
  cpu.after_syscall = Any64("after a system call");
}

// A setcontext of what getcontext and makecontext made goes on in the function
// that makecontext was given, on the new stack, with its argument. The proof is
// of the machine code of the C library that is linked.
//
// README.md says what is taken for granted.
PROOF(ContextTest, ANewStackBeginsInItsFunction) {
  const GlibcCode &glibc = LinkedGlibc();
  Addresses at = AnyAddresses();
  Assume(at.there % kStackAlignment == 0);
  Memory memory;
  Anything(memory.buffer);
  Anything(memory.here);
  Anything(memory.there);
  Anything(memory.thread);
  Anything(memory.guard);
  SetUpThread(at, memory);

  // The call of getcontext(buffer).
  Cpu called;
  Anything(called.registers);
  AnyControls(called);
  called.fs_base = at.thread;
  uint64_t caller = SetUpCall(at, glibc.getcontext, memory, called);
  Cpu cpu = called;
  Memory before = memory;
  Outcome outcome = RunUntilReturn(glibc, at, memory, cpu);
  EXPECT_TRUE(outcome == Outcome::kLeft);
  EXPECT_TRUE(cpu.rip == caller);
  EXPECT_TRUE(static_cast<uint32_t>(cpu.At(Register::kRax)) == 0);
  EXPECT_TRUE(cpu.At(Register::kRsp) == StackPointerIn(at.here) + kWordBytes);
  EXPECT_TRUE(SameKept(cpu, called));
  EXPECT_TRUE(X87Control(cpu) == X87Control(called));
  EXPECT_TRUE(cpu.mxcsr == called.mxcsr);
  EXPECT_TRUE(cpu.signal_mask == called.signal_mask);
  EXPECT_TRUE(Same(memory.here, before.here, kBelow));
  EXPECT_TRUE(Same(memory.there, before.there));
  EXPECT_TRUE(Same(memory.thread, before.thread));
  EXPECT_TRUE(Same(memory.guard, before.guard));
  EXPECT_TRUE(Same(memory.guard_address, before.guard_address));

  // The program fills the context in. The stack ends where `there` does, and is
  // at least as long.
  uint64_t size = Any64("size");
  Assume(size >= sizeof(Stack));
  SetUpContext(at, size, /*link=*/Any64("link"), memory);

  // Then makecontext(buffer, function, 1, argument).
  Anything(memory.here);
  uint64_t function = Any64("function");
  Assume(IsOutside(at, function));
  uint64_t argument = Any64("argument");
  Anything(cpu.registers);
  AnyControls(cpu);
  SetUpMakecontext(at, function, argument, cpu);
  // An int: what is above it means nothing.
  cpu.At(Register::kRdx) |= Any64("above") << kHalfBits;
  caller = SetUpCall(at, glibc.makecontext, memory, cpu);
  Cpu start = cpu;
  before = memory;
  outcome = RunUntilReturn(glibc, at, memory, cpu);
  EXPECT_TRUE(outcome == Outcome::kLeft);
  EXPECT_TRUE(cpu.rip == caller);
  EXPECT_TRUE(cpu.At(Register::kRsp) == StackPointerIn(at.here) + kWordBytes);
  EXPECT_TRUE(SameKept(cpu, start));
  EXPECT_TRUE(X87Control(cpu) == X87Control(start));
  EXPECT_TRUE(cpu.mxcsr == start.mxcsr);
  EXPECT_TRUE(cpu.signal_mask == start.signal_mask);
  EXPECT_TRUE(Same(memory.here, before.here, kBelow));
  EXPECT_TRUE(Same(memory.thread, before.thread));
  EXPECT_TRUE(Same(memory.guard, before.guard));
  EXPECT_TRUE(Same(memory.guard_address, before.guard_address));

  // Then setcontext(buffer).
  Anything(memory.here);
  Anything(cpu.registers);
  AnyControls(cpu);
  SetUpCall(at, glibc.setcontext, memory, cpu);
  before = memory;
  outcome = RunUntilReturn(glibc, at, memory, cpu);
  EXPECT_TRUE(outcome == Outcome::kLeft);
  EXPECT_TRUE(cpu.rip == function);
  EXPECT_TRUE(cpu.At(Register::kRdi) == argument);
  // As if a CALL had just begun it.
  EXPECT_TRUE(cpu.At(Register::kRsp) == EndOf(at.there) - kTaken);
  EXPECT_TRUE(cpu.At(Register::kRsp) % kStackAlignment == kWordBytes);
  EXPECT_TRUE(X87Control(cpu) == X87Control(called));
  EXPECT_TRUE(cpu.mxcsr == called.mxcsr);
  EXPECT_TRUE(cpu.signal_mask == called.signal_mask);
  EXPECT_TRUE(Same(memory.here, before.here, kBelow));
  EXPECT_TRUE(Same(memory.thread, before.thread));
  EXPECT_TRUE(Same(memory.guard, before.guard));
  EXPECT_TRUE(Same(memory.guard_address, before.guard_address));
  EXPECT_TRUE(Same(memory.buffer, before.buffer));
  // It returns into the function, by way of the word below them.
  EXPECT_TRUE(Same(memory.there, before.there, kFirstTaken));
  memory.there.at(kFirstTaken - 1) = before.there.at(kFirstTaken - 1);
  EXPECT_TRUE(Same(memory.there, before.there));
  SOMETIMES(size == sizeof(Stack));
  SOMETIMES(argument == 0);
}

}  // namespace
}  // namespace bedrock
