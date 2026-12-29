// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// x86-64 machine code, one instruction at a time, as a C++ program that
// crux-llvm can run for every value of the registers and the memory
// (README.md). It has the instructions that glibc's setjmp and longjmp use, and
// stops at any other.
//
// AMD64 Architecture Programmer's Manual, volume 3, says what each does.
#ifndef BEDROCK_MACHINE_CODE_X86_64_H_
#define BEDROCK_MACHINE_CODE_X86_64_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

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
  // False after an instruction that leaves one of these undefined, or whose
  // flags are not modelled. Nothing may read them then.
  bool known = false;
  bool carry = false;
  bool zero = false;
  bool sign = false;
  bool overflow = false;
};

struct Cpu {
  std::array<uint64_t, kRegisters> registers = {};
  uint64_t rip = 0;
  uint64_t fs_base = 0;
  Flags flags;

  uint64_t &At(Register number) {
    return registers.at(static_cast<size_t>(number));
  }
};

// Memory from the address `base` on. Regions do not overlap, and none goes past
// the last address.
struct Region {
  uint64_t base;
  std::span<uint64_t> words;
};

// Code at `offset` from where the program is loaded.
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
  // The code is not one of the instructions that are here.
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
