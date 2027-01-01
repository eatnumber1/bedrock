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

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_STAND_INS_X86_64_CODE_H_
