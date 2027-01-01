// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The machine code of the texts in x86_64.c, as functions. That clang makes
// these bytes of them is what x86_64_code_test.cc compares.
#ifndef BEDROCK_EQUIVALENCE_STAND_INS_X86_64_CODE_H_
#define BEDROCK_EQUIVALENCE_STAND_INS_X86_64_CODE_H_

#include <array>
#include <cstddef>
#include <cstdint>

namespace bedrock {

// bt %rsi, (%rdi); setb %al; ret
inline constexpr auto kTestBit =
    std::to_array<uint8_t>({0x48, 0x0f, 0xa3, 0x37, 0x0f, 0x92, 0xc0, 0xc3});
// bt $0, (%rdi); setb %al; ret
inline constexpr auto kTestConstantBit = std::to_array<uint8_t>(
    {0x48, 0x0f, 0xba, 0x27, 0x00, 0x0f, 0x92, 0xc0, 0xc3});
// source: AMD64 Architecture Programmer's Manual, volume 3, "BT": the number is
// the last byte, after REX, two of the opcode and ModRM.
inline constexpr size_t kConstantOfTest = 4;

// Those without the prefix are the rest of each.
// lock bts %rsi, (%rdi); ret
inline constexpr auto kSetBit =
    std::to_array<uint8_t>({0xf0, 0x48, 0x0f, 0xab, 0x37, 0xc3});
// lock bts $0, (%rdi); ret
inline constexpr auto kSetConstantBit =
    std::to_array<uint8_t>({0xf0, 0x48, 0x0f, 0xba, 0x2f, 0x00, 0xc3});
// lock btr %rsi, (%rdi); ret
inline constexpr auto kClearBit =
    std::to_array<uint8_t>({0xf0, 0x48, 0x0f, 0xb3, 0x37, 0xc3});
// lock btr $0, (%rdi); ret
inline constexpr auto kClearConstantBit =
    std::to_array<uint8_t>({0xf0, 0x48, 0x0f, 0xba, 0x37, 0x00, 0xc3});
// source: the same, "LOCK prefix": it is a byte of its own, before all others.
inline constexpr size_t kLockBytes = 1;
// source: the same, "BTS": as of BT, and the prefix is ahead of it.
inline constexpr size_t kConstantOfChange = 5;

// lock bts %rsi, (%rdi); setb %al; ret
inline constexpr auto kTestAndSetBit = std::to_array<uint8_t>(
    {0xf0, 0x48, 0x0f, 0xab, 0x37, 0x0f, 0x92, 0xc0, 0xc3});
// lock bts $0, (%rdi); setb %al; ret
inline constexpr auto kTestAndSetConstantBit = std::to_array<uint8_t>(
    {0xf0, 0x48, 0x0f, 0xba, 0x2f, 0x00, 0x0f, 0x92, 0xc0, 0xc3});
// lock btr %rsi, (%rdi); setb %al; ret
inline constexpr auto kTestAndClearBit = std::to_array<uint8_t>(
    {0xf0, 0x48, 0x0f, 0xb3, 0x37, 0x0f, 0x92, 0xc0, 0xc3});
// lock btr $0, (%rdi); setb %al; ret
inline constexpr auto kTestAndClearConstantBit = std::to_array<uint8_t>(
    {0xf0, 0x48, 0x0f, 0xba, 0x37, 0x00, 0x0f, 0x92, 0xc0, 0xc3});

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_STAND_INS_X86_64_CODE_H_
