// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_MACHINE_CODE_JUMP_SCENE_H_
#define BEDROCK_MACHINE_CODE_JUMP_SCENE_H_

#include <setjmp.h>

#include <array>
#include <cstddef>
#include <cstdint>

#include "bedrock/machine_code/glibc_code.h"
#include "bedrock/machine_code/x86_64.h"

namespace bedrock {

// How many words of a stack a call may use.
// chosen: more than any build does, or its proof is red.
inline constexpr size_t kBelow = 16;
// chosen: enough of the caller's, from the return address on, to see that they
// are left alone.
inline constexpr size_t kAbove = 4;
using Stack = std::array<uint64_t, kBelow + kAbove>;

// The parts of a thread's memory that the calls read, as words from its
// beginning.
//
// The address of that memory (`self` in sysdeps/x86_64/nptl/tls.h of glibc).
inline constexpr size_t kSelf = 0x10 / kWordBytes;
// `pointer_guard`, in the same place.
inline constexpr size_t kGuard = 0x30 / kWordBytes;
// `feature_1`, in the same place.
inline constexpr size_t kFeatures = 0x48 / kWordBytes;
// The bit of kFeatures that says that the thread has a shadow stack.
inline constexpr uint64_t kShadowStack = 2;
// The handlers of _pthread_cleanup_push, which longjmp runs (`cleanup` in
// nptl/descr.h of glibc).
inline constexpr size_t kCleanup = 0x2f8 / kWordBytes;
// chosen: more than any of these.
inline constexpr size_t kThreadWords = 0x6a0 / kWordBytes;

// chosen: more than any build needs. A longjmp takes about 60.
inline constexpr size_t kMostSteps = 200;

// Where everything is.
struct Addresses {
  uint64_t program;
  uint64_t buffer;
  uint64_t here;
  uint64_t there;
  uint64_t thread;
  uint64_t guard;
};

// chosen: any that keep them apart, as a C library is shorter than the first.
inline constexpr Addresses kSomeAddresses = {.program = 0x1000'0000,
                                             .buffer = 0x2000'0000,
                                             .here = 0x3000'0000,
                                             .there = 0x4000'0000,
                                             .thread = 0x5000'0000,
                                             .guard = 0x6000'0000};

// One for each part of Memory.
inline constexpr size_t kRegions = 6;

// The memory that a setjmp on the stack `here`, and a longjmp to it from the
// stack `there`, may use.
struct Memory {
  std::array<uint64_t, sizeof(jmp_buf) / kWordBytes> buffer = {};
  Stack here = {};
  Stack there = {};
  std::array<uint64_t, kThreadWords> thread = {};
  std::array<uint64_t, 1> guard = {};
  // What the C library has at GlibcCode::guard_address.
  std::array<uint64_t, 1> guard_address = {};

  std::array<Region, kRegions> At(const Addresses &addresses, const GlibcCode &glibc);
};

// The stack pointer as a call on the stack at `stack` begins: it is that of the
// return address.
inline uint64_t StackPointerIn(uint64_t stack) {
  return stack + (kBelow * kWordBytes);
}

// What a thread has when it has no shadow stack and no cleanup handler, and
// `memory.guard_address` for `addresses`.
void SetUpThread(const Addresses &addresses, Memory &memory);

// Runs from `cpu.rip` until the program is left, which should be a return.
// kDone if it is not left after kMostSteps.
Outcome RunUntilReturn(const GlibcCode &glibc, const Addresses &addresses,
                       Memory &memory, Cpu &cpu);

}  // namespace bedrock

#endif  // BEDROCK_MACHINE_CODE_JUMP_SCENE_H_
