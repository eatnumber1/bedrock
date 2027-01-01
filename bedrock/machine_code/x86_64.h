// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// x86-64 machine code, one instruction at a time, as a C++ program that
// crux-llvm can run for every value of the registers and the memory
// (README.md). It has the instructions, and the system call, that glibc's
// setjmp, longjmp, getcontext, makecontext and setcontext use, and those that
// Linux writes in assembly for bits and counters
// (//bedrock/equivalence/stand_ins). It stops at any other.
//
// AMD64 Architecture Programmer's Manual, volume 3, says what each does.
#ifndef BEDROCK_MACHINE_CODE_X86_64_H_
#define BEDROCK_MACHINE_CODE_X86_64_H_

// include-cleaner looks for the SIG* macros in <signal.h>, not <csignal>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros' header
#include <signal.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "absl/base/attributes.h"

namespace bedrock {

// The general registers, by their numbers in an instruction.
enum class Register : uint8_t {
  kRax,
  kRcx,
  kRdx,
  kRbx,
  kRsp,
  kRbp,
  kRsi,
  kRdi,
  kR8,
  kR9,
  kR10,
  kR11,
  kR12,
  kR13,
  kR14,
  kR15,
};
inline constexpr size_t kRegisters = static_cast<size_t>(Register::kR15) + 1;
inline constexpr size_t kWordBytes = sizeof(uint64_t);
// The bits of an operand of four bytes, half a word.
inline constexpr uint32_t kHalfBits = 32;

struct Flags {
  // False after an instruction that leaves the carry undefined, or whose flags
  // are not modelled. Nothing may read it then.
  bool carry_known = false;
  // The same of the others. An INC leaves the carry as it was.
  bool others_known = false;
  bool carry = false;
  bool zero = false;
  bool sign = false;
  bool overflow = false;
};

// The environment of the x87 unit as FNSTENV stores it: the control word is the
// low half of the first (AMD64 Architecture Programmer's Manual, volume 2,
// 11.4.2). The last four say where the last x87 instruction was. A CPU may lose
// them when the kernel runs another thread, so FLDENV leaves them alone here:
// whoever sets a Cpu says what they are.
inline constexpr size_t kX87Kept = 3;    // the control, status and tag words
inline constexpr size_t kX87Halves = 7;  // in all
using X87 = std::array<uint32_t, kX87Halves>;
// That of a new program.
inline constexpr X87 kNewX87 = {0xffff'037f, 0xffff'0000, 0xffff'ffff, 0,
                                0,           0,           0xffff'0000};
// MXCSR of a new program.
inline constexpr uint32_t kNewMxcsr = 0x1f80;
// The bits of MXCSR that are here. LDMXCSR of one that the CPU does not have is
// a fault. AMD's have bit 17 too, for misaligned operands (volume 1, 4.2.2),
// which a program must ask for.
inline constexpr uint32_t kMxcsrBits = 0xffff;

// The place of `signal` in a mask of signals.
constexpr uint64_t MaskOf(int signal) { return uint64_t{1} << (signal - 1); }
// Those that no thread can block: rt_sigprocmask(2) leaves them out.
inline constexpr uint64_t kNeverBlocked = MaskOf(SIGKILL) | MaskOf(SIGSTOP);

struct Cpu {
  std::array<uint64_t, kRegisters> registers = {};
  uint64_t rip = 0;
  uint64_t fs_base = 0;
  Flags flags;
  X87 x87 = kNewX87;
  uint32_t mxcsr = kNewMxcsr;

  // The kernel's: the signals that the thread has blocked.
  uint64_t signal_mask = 0;
  // What a system call leaves in %r11: the flags register, of which `flags` is
  // only a part.
  uint64_t after_syscall = 0;

  // The address of what the last instruction read of the program itself, or 0.
  uint64_t constant = 0;

  uint64_t &At(Register number) ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return registers.at(static_cast<size_t>(number));
  }
};

// Memory from the address `base` on. Regions do not overlap, and none goes past
// the last address.
struct Region {
  uint64_t base;
  std::span<uint64_t> words;
};

// Code, or data that nothing changes, at `offset` from where the program is
// loaded.
struct Code {
  uint64_t offset;
  std::span<const uint8_t> bytes;
};

struct Program {
  uint64_t base;
  std::span<const Code> code;
};

enum class Outcome : uint8_t {
  kDone,
  // `rip` is not in the program.
  kLeft,
  // The code is not one of the instructions or system calls that are here.
  kUnknownInstruction,
  // It reads or writes what is in no region, or not at a multiple of its size.
  kNoSuchMemory,
  // It reads flags that are not known.
  kUnknownFlags,
};

// Runs the instruction at `cpu.rip`. Unless the outcome is kDone, `cpu` and the
// memory mean nothing afterwards.
Outcome Step(const Program &program, std::span<const Region> memory, Cpu &cpu);

}  // namespace bedrock

#endif  // BEDROCK_MACHINE_CODE_X86_64_H_
