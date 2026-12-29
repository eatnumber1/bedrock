// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "bedrock/machine_code/glibc_code.h"
#include "bedrock/machine_code/jump_scene.h"
#include "bedrock/machine_code/x86_64.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/proof/proved_test.h"

namespace bedrock {
namespace {

void Assume(bool condition) {
  CrucibleAssume(condition ? 1 : 0, "setjmp_test.cc", __LINE__);
}

void Anything(std::span<uint64_t> words) {
  for (uint64_t &word : words) word = Any64("word");
}

// Whether `size` bytes at `address` go past the last address.
bool Wraps(uint64_t address, uint64_t size) { return address + size < address; }

// Whether the two share no byte. Without `&&`, as each would be a path.
bool Apart(uint64_t a, uint64_t a_size, uint64_t b, uint64_t b_size) {
  return static_cast<bool>(static_cast<int>(a + a_size <= b) |
                           static_cast<int>(b + b_size <= a));
}

// More than any C library is long.
constexpr uint64_t kProgramBytes = uint64_t{1} << 24;

// Anywhere, but that nothing overlaps.
Addresses AnyAddresses() {
  Addresses at = {.program = Any64("program"),
                  .buffer = Any64("buffer"),
                  .here = Any64("here"),
                  .there = Any64("there"),
                  .thread = Any64("thread"),
                  .guard = Any64("guard")};
  std::array starts = {at.program, at.buffer, at.here,
                                    at.there,   at.thread, at.guard};
  std::array sizes = {
      kProgramBytes, sizeof(Memory::buffer), sizeof(Stack),
      sizeof(Stack), sizeof(Memory::thread), sizeof(Memory::guard)};
  for (size_t i = 0; i < starts.size(); ++i) {
    Assume(!Wraps(starts.at(i), sizes.at(i)));
    for (size_t j = 0; j < i; ++j) {
      Assume(Apart(starts.at(i), sizes.at(i), starts.at(j), sizes.at(j)));
    }
  }
  return at;
}

// The same words from `from` on.
//
// This one and SameKept are not optimized: clang makes vectors of what they
// do, and crux ends at the lanes that it does not use.
[[clang::optnone, gnu::noinline]] bool Same(std::span<const uint64_t> a,
                                            std::span<const uint64_t> b,
                                            size_t from = 0) {
  uint64_t different = 0;
  for (size_t i = from; i < a.size(); ++i) different |= a[i] ^ b[i];
  return different == 0;
}

// The registers that a call gives back as they were (System V ABI for AMD64,
// 3.2.1), but for the stack pointer.
constexpr std::array kKept = {Register::kRbx, Register::kRbp, Register::kR12,Register::kR13, Register::kR14, Register::kR15};
[[clang::optnone, gnu::noinline]] bool SameKept(const Cpu &a, const Cpu &b) {
  uint64_t different = 0;
  for (Register kept : kKept) {
    auto number = static_cast<size_t>(kept);
    different |= a.registers.at(number) ^ b.registers.at(number);
  }
  return different == 0;
}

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
  Assume(caller - at.program >= kProgramBytes);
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
  Assume(memory.there.at(kBelow) - at.program >= kProgramBytes);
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
