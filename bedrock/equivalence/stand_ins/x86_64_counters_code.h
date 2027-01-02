// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The machine code of the texts in x86_64_counters.c, as functions. That clang
// makes these bytes of them is what x86_64_code_test.cc compares.
#ifndef BEDROCK_EQUIVALENCE_STAND_INS_X86_64_COUNTERS_CODE_H_
#define BEDROCK_EQUIVALENCE_STAND_INS_X86_64_COUNTERS_CODE_H_

#include <array>
#include <cstddef>
#include <cstdint>

namespace bedrock {

// lock orb %sil, (%rdi); ret
inline constexpr auto kOrByte =
    std::to_array<uint8_t>({0xf0, 0x40, 0x08, 0x37, 0xc3});
// lock orb $0, (%rdi); ret
inline constexpr auto kOrConstantByte =
    std::to_array<uint8_t>({0xf0, 0x80, 0x0f, 0x00, 0xc3});
// lock andb %sil, (%rdi); ret
inline constexpr auto kAndByte =
    std::to_array<uint8_t>({0xf0, 0x40, 0x20, 0x37, 0xc3});
// lock andb $0, (%rdi); ret
inline constexpr auto kAndConstantByte =
    std::to_array<uint8_t>({0xf0, 0x80, 0x27, 0x00, 0xc3});
// source: AMD64 Architecture Programmer's Manual, volume 3, "OR": the number is
// after the prefix, the opcode and ModRM.
inline constexpr size_t kNumberOfByte = 3;

// lock incl (%rdi); ret
inline constexpr auto kIncrement =
    std::to_array<uint8_t>({0xf0, 0xff, 0x07, 0xc3});
// lock incq (%rdi); ret
inline constexpr auto kIncrementLong =
    std::to_array<uint8_t>({0xf0, 0x48, 0xff, 0x07, 0xc3});
// lock decl (%rdi); ret
inline constexpr auto kDecrement =
    std::to_array<uint8_t>({0xf0, 0xff, 0x0f, 0xc3});
// lock decl (%rdi); sete %al; ret
inline constexpr auto kDecrementTo0 =
    std::to_array<uint8_t>({0xf0, 0xff, 0x0f, 0x0f, 0x94, 0xc0, 0xc3});

// lock addq %rsi, (%rdi); ret
inline constexpr auto kAddLong =
    std::to_array<uint8_t>({0xf0, 0x48, 0x01, 0x37, 0xc3});
// lock addq $0, (%rdi); ret
inline constexpr auto kAddConstantLong =
    std::to_array<uint8_t>({0xf0, 0x48, 0x83, 0x07, 0x00, 0xc3});
// lock addq $0x1000, (%rdi); ret
inline constexpr auto kAddWideConstantLong = std::to_array<uint8_t>(
    {0xf0, 0x48, 0x81, 0x07, 0x00, 0x10, 0x00, 0x00, 0xc3});
// lock subq %rsi, (%rdi); sete %al; ret
inline constexpr auto kSubtractLongTo0 =
    std::to_array<uint8_t>({0xf0, 0x48, 0x29, 0x37, 0x0f, 0x94, 0xc0, 0xc3});
// lock subq $0, (%rdi); sete %al; ret
inline constexpr auto kSubtractConstantLongTo0 = std::to_array<uint8_t>(
    {0xf0, 0x48, 0x83, 0x2f, 0x00, 0x0f, 0x94, 0xc0, 0xc3});
// lock subq $0x1000, (%rdi); sete %al; ret
inline constexpr auto kSubtractWideConstantLongTo0 = std::to_array<uint8_t>(
    {0xf0, 0x48, 0x81, 0x2f, 0x00, 0x10, 0x00, 0x00, 0x0f, 0x94, 0xc0, 0xc3});
// source: the same, "ADD": there is a REX prefix too.
inline constexpr size_t kNumberOfLong = 4;

// mov %esi, %eax; lock xadd %eax, (%rdi); ret
inline constexpr auto kFetchAdd =
    std::to_array<uint8_t>({0x89, 0xf0, 0xf0, 0x0f, 0xc1, 0x07, 0xc3});
// mov %rsi, %rax; lock xadd %rax, (%rdi); ret
inline constexpr auto kFetchAddLong = std::to_array<uint8_t>(
    {0x48, 0x89, 0xf0, 0xf0, 0x48, 0x0f, 0xc1, 0x07, 0xc3});
// mov %rsi, %rax; xchg %rax, (%rdi); ret
inline constexpr auto kExchange =
    std::to_array<uint8_t>({0x48, 0x89, 0xf0, 0x48, 0x87, 0x07, 0xc3});
// mov %rdx, %rax; lock cmpxchg %rsi, (%rdi); ret
inline constexpr auto kCompareExchange = std::to_array<uint8_t>(
    {0x48, 0x89, 0xd0, 0xf0, 0x48, 0x0f, 0xb1, 0x37, 0xc3});

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_STAND_INS_X86_64_COUNTERS_CODE_H_
