// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// No proof: same_as_cpu_test.cc says what was tried.
#include "bedrock/machine_code/x86_64.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <random>
#include <span>
#include <string>
#include <vector>

#include "absl/status/status_matchers.h"
#include "bedrock/machine_code/glibc_code.h"
#include "bedrock/machine_code/jump_scene.h"
#include "bedrock/machine_code/testonly/real_cpu.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::testing::Eq;

struct Snippet {
  std::string name;
  std::vector<uint8_t> bytes;
};

// chosen: any, so that each run has the same values.
constexpr uint64_t kSeed = 1;

// chosen: enough for each order of %rcx and %rdx.
constexpr int kTimes = 16;

// chosen: anywhere in the program, and at no multiple of 8.
constexpr uint64_t kPlace = 0x1003;

// The state that every snippet begins with: any but for %rdi, the buffer, %rbp
// and %rsp, a stack, %r11, a place to go to, and %rcx and %rdx, small numbers
// of which each may be the greater.
Cpu StateFor(const Addresses &at, std::mt19937_64 &random) {
  Cpu cpu;
  std::ranges::generate(cpu.registers, std::ref(random));
  cpu.rip = at.program + kPlace;
  cpu.fs_base = at.thread;
  cpu.At(Register::kRdi) = at.buffer;
  cpu.At(Register::kR12) = at.buffer;
  cpu.At(Register::kR11) = at.program;
  cpu.At(Register::kRsp) = StackPointerIn(at.here);
  cpu.At(Register::kRbp) = StackPointerIn(at.here) - kWordBytes;
  cpu.At(Register::kRcx) = random() % 2;
  cpu.At(Register::kRdx) = random() % 2;
  return cpu;
}

class SnippetTest : public ::testing::TestWithParam<Snippet> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(SnippetTest, DoesWhatTheCpuDoes) {
  Code code = {.offset = kPlace, .bytes = GetParam().bytes};
  GlibcCode program = {.code = std::span(&code, 1),
                       .setjmp = 0,
                       .longjmp = 0,
                       .guard_address = 0};
  ASSERT_OK_AND_ASSIGN(RealCpu real, RealCpu::Start());
  Addresses at = real.addresses();
  // The same in each run on purpose, and nothing secret comes of it.
  // NOLINTNEXTLINE(bugprone-random-generator-seed,cert-msc32-c,cert-msc51-cpp)
  std::mt19937_64 random(kSeed);
  for (int i = 0; i < kTimes; ++i) {
    Memory memory;
    for (const Region &region : memory.At(at, program)) {
      std::ranges::generate(region.words, std::ref(random));
    }
    Cpu cpu = StateFor(at, random);
    EXPECT_THAT(real.RunBoth(program, memory, cpu),
                IsOkAndHolds(Outcome::kLeft));
  }
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, SnippetTest,
    ::testing::ValuesIn(std::vector<Snippet>{
        {"push_and_pop", {0x55, 0x41, 0x54, 0x5b, 0x41, 0x5c}},
        {"leave", {0xc9}},
        {"push_and_ret", {0x41, 0x53, 0xc3}},
        {"call", {0xe8, 0x10, 0x00, 0x00, 0x00}},
        {"call_with_a_prefix_of_the_linker",
         {0x67, 0xe8, 0x10, 0x00, 0x00, 0x00}},
        {"call_of_a_register", {0x41, 0xff, 0xd3}},
        {"jmp", {0xe9, 0x10, 0x00, 0x00, 0x00}},
        {"short_jmp_back", {0xeb, 0x80}},
        {"jmp_to_a_register", {0x41, 0xff, 0xe3}},
        {"nop_with_a_segment", {0x2e, 0x90}},
        {"endbr64_and_nops", {0xf3, 0x0f, 0x1e, 0xfa, 0x90, 0x66, 0x90}},
        {"mov_between_registers", {0x48, 0x89, 0xf0, 0x89, 0xf3}},
        {"mov_to_memory", {0x4c, 0x89, 0x6f, 0x18, 0x89, 0x77, 0x40}},
        {"mov_to_the_high_half", {0x89, 0x77, 0x44}},
        {"mov_from_memory",
         {0x48, 0x8b, 0x1f, 0x8b, 0x47, 0x40, 0x8b, 0x47, 0x44}},
        {"mov_from_far_in_memory", {0x48, 0x8b, 0x9f, 0x80, 0x00, 0x00, 0x00}},
        {"mov_from_r12", {0x41, 0x8b, 0x44, 0x24, 0x40}},
        {"mov_of_a_number", {0xb8, 0x01, 0x00, 0x00, 0x80}},
        {"mov_of_a_number_with_a_sign",
         {0x48, 0xc7, 0xc0, 0xff, 0xff, 0xff, 0xff}},
        {"mov_from_the_thread",
         {0x64, 0x48, 0x8b, 0x04, 0x25, 0x10, 0x00, 0x00, 0x00}},
        {"lea", {0x48, 0x8d, 0x54, 0x24, 0x08, 0x8d, 0x57, 0x08}},
        {"lea_from_rip", {0x48, 0x8d, 0x05, 0x10, 0x00, 0x00, 0x00}},
        {"add", {0x48, 0x01, 0xf0, 0x03, 0x47, 0x08}},
        {"or", {0x48, 0x09, 0xf0}},
        {"and", {0x21, 0xf0}},
        {"sub", {0x48, 0x29, 0xf0, 0x2b, 0x47, 0x08}},
        {"sub_of_a_number",
         {0x48, 0x83, 0xec, 0x08, 0x48, 0x81, 0xec, 0x80, 0x00, 0x00, 0x00}},
        {"add_to_memory", {0x48, 0x83, 0x07, 0xff}},
        {"xor", {0x48, 0x33, 0x07, 0x31, 0xc0}},
        {"cmp", {0x48, 0x39, 0xd1, 0x3b, 0xc8}},
        {"test", {0x85, 0xc0, 0x48, 0x85, 0xc9}},
        {"test_in_the_thread",
         {0x64, 0xf7, 0x04, 0x25, 0x48, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00,
          0x00}},
        {"an_index", {0x48, 0x8b, 0x04, 0xcf, 0x8b, 0x04, 0x8f}},
        // mov %rcx, %r9; mov (%rdi,%r9,8), %rax
        {"an_index_of_a_new_register",
         {0x49, 0x89, 0xc9, 0x4a, 0x8b, 0x04, 0xcf}},
        {"an_index_without_a_base",
         {0x48, 0x8d, 0x04, 0xd5, 0x08, 0x00, 0x00, 0x00}},
        {"add_to_rax",
         {0x05, 0x01, 0x00, 0x00, 0x80, 0x48, 0x05, 0xff, 0xff, 0xff, 0xff}},
        {"cmp_with_rax", {0x48, 0x3d, 0x01, 0xf0, 0xff, 0xff}},
        {"shl", {0x48, 0xc1, 0xe6, 0x03, 0xc1, 0xe3, 0x03}},
        {"movslq", {0x48, 0x63, 0xc6, 0x48, 0x63, 0x5f, 0x04}},
        {"cltq", {0x48, 0x98}},
        {"testb", {0xf6, 0x47, 0x01, 0x82, 0xf6, 0x47, 0x06, 0x01}},
        {"long_nops",
         {0x0f, 0x1f, 0x00, 0x66, 0x2e, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00,
          0x00, 0x00}},
        {"jmp_without_tracking", {0x3e, 0x41, 0xff, 0xe3}},
        // Its own bytes.
        {"movslq_from_the_program", {0x48, 0x63, 0x05, 0xf9, 0xff, 0xff, 0xff}},
        {"rotates", {0x48, 0xc1, 0xc0, 0x11, 0x49, 0xc1, 0xc8, 0x11}},
        // cmp %rdx, %rcx, and then each condition, to jump over a NOP.
        {"jo", {0x48, 0x39, 0xd1, 0x70, 0x01, 0x90}},
        {"jno", {0x48, 0x39, 0xd1, 0x71, 0x01, 0x90}},
        {"jb", {0x48, 0x39, 0xd1, 0x72, 0x01, 0x90}},
        {"jae", {0x48, 0x39, 0xd1, 0x73, 0x01, 0x90}},
        {"je", {0x48, 0x39, 0xd1, 0x74, 0x01, 0x90}},
        {"jne", {0x48, 0x39, 0xd1, 0x75, 0x01, 0x90}},
        {"jbe", {0x48, 0x39, 0xd1, 0x76, 0x01, 0x90}},
        {"ja", {0x48, 0x39, 0xd1, 0x77, 0x01, 0x90}},
        {"js", {0x48, 0x39, 0xd1, 0x78, 0x01, 0x90}},
        {"jns", {0x48, 0x39, 0xd1, 0x79, 0x01, 0x90}},
        {"jl", {0x48, 0x39, 0xd1, 0x7c, 0x01, 0x90}},
        {"jge", {0x48, 0x39, 0xd1, 0x7d, 0x01, 0x90}},
        {"jle", {0x48, 0x39, 0xd1, 0x7e, 0x01, 0x90}},
        {"jg", {0x48, 0x39, 0xd1, 0x7f, 0x01, 0x90}},
        {"long_je",
         {0x48, 0x39, 0xd1, 0x0f, 0x84, 0x01, 0x00, 0x00, 0x00, 0x90}},
        {"cmove", {0x39, 0xd1, 0x0f, 0x44, 0xd8}},
        {"cmovne", {0x48, 0x39, 0xd1, 0x48, 0x0f, 0x45, 0xc3}},
        // cmp %rdx, %rcx; setb %al; setne %r9b; sete %sil
        {"setcc",
         {0x48, 0x39, 0xd1, 0x0f, 0x92, 0xc0, 0x41, 0x0f, 0x95, 0xc1, 0x40,
          0x0f, 0x94, 0xc6}},
        // bt %rcx, %rax; setb %al; bt %rsi, %rax: any number of a bit.
        {"bt_of_a_register",
         {0x48, 0x0f, 0xa3, 0xc8, 0x0f, 0x92, 0xc0, 0x48, 0x0f, 0xa3, 0xf0}},
        {"bt_of_memory", {0x48, 0x0f, 0xa3, 0x0f, 0x0f, 0x92, 0xc0}},
        // bt $69, %rax; setb %al; bt $3, (%rdi)
        {"bt_of_a_number",
         {0x48, 0x0f, 0xba, 0xe0, 0x45, 0x0f, 0x92, 0xc0, 0x48, 0x0f, 0xba,
          0x27, 0x03}},
        // mov $200, %esi; bt %rsi, (%rdi); setae %al
        {"bt_behind_the_operand",
         {0xbe, 0xc8, 0x00, 0x00, 0x00, 0x48, 0x0f, 0xa3, 0x37, 0x0f, 0x93,
          0xc0}},
        // mov $-65, %rsi; bt %rsi, 24(%rdi): the last of 8(%rdi).
        {"bt_before_the_operand",
         {0x48, 0xc7, 0xc6, 0xbf, 0xff, 0xff, 0xff, 0x48, 0x0f, 0xa3, 0x77,
          0x18}},
        // bts %rcx, %rax; setb %al; btr %rsi, %rax; setb %bl
        {"bts_and_btr_of_a_register",
         {0x48, 0x0f, 0xab, 0xc8, 0x0f, 0x92, 0xc0, 0x48, 0x0f, 0xb3, 0xf0,
          0x0f, 0x92, 0xc3}},
        // mov $200, %esi; bts %rsi, (%rdi); mov $-65, %rsi; lock btr %rsi,
        // 24(%rdi); setb %al
        {"bts_and_btr_beside_the_operand",
         {0xbe, 0xc8, 0x00, 0x00, 0x00, 0x48, 0x0f, 0xab, 0x37,
          0x48, 0xc7, 0xc6, 0xbf, 0xff, 0xff, 0xff, 0xf0, 0x48,
          0x0f, 0xb3, 0x77, 0x18, 0x0f, 0x92, 0xc0}},
        // lock bts $3, (%rdi); setb %al; lock btr $69, 8(%rdi); setb %bl;
        // bts $4, %rax; btr $5, %rax
        {"bts_and_btr_of_a_number",
         {0xf0, 0x48, 0x0f, 0xba, 0x2f, 0x03, 0x0f, 0x92, 0xc0, 0xf0,
          0x48, 0x0f, 0xba, 0x77, 0x08, 0x45, 0x0f, 0x92, 0xc3, 0x48,
          0x0f, 0xba, 0xe8, 0x04, 0x48, 0x0f, 0xba, 0xf0, 0x05}},
        // lock addq $-1, (%rdi); lock sub %rsi, 8(%rdi); lock xorl %eax,
        // 4(%rdi)
        {"lock_of_arithmetic",
         {0xf0, 0x48, 0x83, 0x07, 0xff, 0xf0, 0x48, 0x29, 0x77, 0x08, 0xf0,
          0x31, 0x47, 0x04}},
        // lock orb %sil, 3(%rdi); lock andb $0x7f, 7(%rdi); orb %al, (%rdi);
        // cmpb $5, 9(%rdi)
        {"arithmetic_of_a_byte",
         {0xf0, 0x40, 0x08, 0x77, 0x03, 0xf0, 0x80, 0x67, 0x07, 0x7f, 0x08,
          0x07, 0x80, 0x7f, 0x09, 0x05}},
        // cmpb $5, %cl; cmp %sil, %al; testb $2, %al; testb $2, %sil
        {"comparison_of_the_byte_of_a_register",
         {0x80, 0xf9, 0x05, 0x40, 0x38, 0xf0, 0xf6, 0xc0, 0x02, 0x40, 0xf6,
          0xc6, 0x02}},
        // cmp %edx, %ecx; lock incl 4(%rdi); setb %al; lock decq 8(%rdi);
        // sete %bl; inc %eax
        {"inc_and_dec_keep_the_carry",
         {0x39, 0xd1, 0xf0, 0xff, 0x47, 0x04, 0x0f, 0x92, 0xc0, 0xf0, 0x48,
          0xff, 0x4f, 0x08, 0x0f, 0x94, 0xc3, 0xff, 0xc0}},
        // mov $1, %eax; mov %rax, (%rdi); lock decq (%rdi); sete %bl; lock
        // decq (%rdi); sets %al
        {"dec_to_0_and_below",
         {0xb8, 0x01, 0x00, 0x00, 0x00, 0x48, 0x89, 0x07, 0xf0, 0x48, 0xff,
          0x0f, 0x0f, 0x94, 0xc3, 0xf0, 0x48, 0xff, 0x0f, 0x0f, 0x98, 0xc0}},
        // lock xadd %eax, 4(%rdi); lock xadd %rsi, 8(%rdi); xadd %eax, %ebx;
        // xadd %rcx, %rcx
        {"xadd",
         {0xf0, 0x0f, 0xc1, 0x47, 0x04, 0xf0, 0x48, 0x0f, 0xc1, 0x77, 0x08,
          0x0f, 0xc1, 0xc3, 0x48, 0x0f, 0xc1, 0xc9}},
        // mov (%rdi), %rax; lock cmpxchg %rsi, (%rdi); sete %bl; mov 16(%rdi),
        // %rax; cmpxchg %ecx, 16(%rdi)
        {"cmpxchg_of_what_is_there",
         {0x48, 0x8b, 0x07, 0xf0, 0x48, 0x0f, 0xb1, 0x37, 0x0f, 0x94, 0xc3,
          0x48, 0x8b, 0x47, 0x10, 0x0f, 0xb1, 0x4f, 0x10}},
        // lock cmpxchg %edx, 12(%rdi); sete %bl; lock cmpxchg %rdx, (%rdi)
        {"cmpxchg_of_something_else",
         {0xf0, 0x0f, 0xb1, 0x57, 0x0c, 0x0f, 0x94, 0xc3, 0xf0, 0x48, 0x0f,
          0xb1, 0x17}},
        // xchg %rsi, (%rdi); lock xchg %eax, 4(%rdi); xchg %eax, %ebx
        {"xchg", {0x48, 0x87, 0x37, 0xf0, 0x87, 0x47, 0x04, 0x87, 0xc3}},
    }),
    CaseName());

struct Refused {
  std::string name;
  std::vector<uint8_t> bytes;
  Outcome outcome;
};

class RefusedTest : public ::testing::TestWithParam<Refused> {};

// What the model does not have is never taken for something else.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RefusedTest, StopsThere) {
  Code code = {.offset = kPlace, .bytes = GetParam().bytes};
  GlibcCode program = {.code = std::span(&code, 1),
                       .setjmp = 0,
                       .longjmp = 0,
                       .guard_address = 0};
  Addresses at = kSomeAddresses;
  // The same in each run on purpose, and nothing secret comes of it.
  // NOLINTNEXTLINE(bugprone-random-generator-seed,cert-msc32-c,cert-msc51-cpp)
  std::mt19937_64 random(kSeed);
  Memory memory;
  Cpu cpu = StateFor(at, random);
  EXPECT_THAT(RunUntilReturn(program, at, memory, cpu), Eq(GetParam().outcome));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, RefusedTest,
    ::testing::ValuesIn(std::vector<Refused>{
        {"syscall", {0x0f, 0x05}, Outcome::kUnknownInstruction},
        {"rdsspq",
         {0xf3, 0x48, 0x0f, 0x1e, 0xc8},
         Outcome::kUnknownInstruction},
        {"a_byte_operand", {0x88, 0x07}, Outcome::kUnknownInstruction},
        {"two_bytes", {0x66, 0x89, 0x07}, Outcome::kUnknownInstruction},
        {"two_bytes_and_a_condition",
         {0x66, 0x0f, 0x44, 0xc1},
         Outcome::kUnknownInstruction},
        {"repeated_condition",
         {0xf3, 0x0f, 0x44, 0xc1},
         Outcome::kUnknownInstruction},
        {"repeated_syscall", {0xf3, 0x0f, 0x05}, Outcome::kUnknownInstruction},
        {"only_a_prefix", {0x64}, Outcome::kUnknownInstruction},
        {"half_an_instruction", {0x48, 0x8b}, Outcome::kUnknownInstruction},
        {"addresses_of_four_bytes",
         {0x67, 0x8b, 0x07},
         Outcome::kUnknownInstruction},
        {"pause", {0xf3, 0x90}, Outcome::kUnknownInstruction},
        {"repeated_long_nop",
         {0xf3, 0x0f, 0x1f, 0x00},
         Outcome::kUnknownInstruction},
        {"ud2", {0x0f, 0x0b}, Outcome::kUnknownInstruction},
        {"movsxd_of_a_half", {0x63, 0xc6}, Outcome::kUnknownInstruction},
        {"cwtl", {0x98}, Outcome::kUnknownInstruction},
        {"shr", {0x48, 0xc1, 0xe8, 0x03}, Outcome::kUnknownInstruction},
        {"testb_of_a_register",
         {0xf6, 0xc4, 0x02},
         Outcome::kUnknownInstruction},
        {"negb", {0xf6, 0x1f, 0x00}, Outcome::kUnknownInstruction},
        {"fld_of_a_register", {0xd9, 0xe1}, Outcome::kUnknownInstruction},
        {"fld", {0xd9, 0x07}, Outcome::kUnknownInstruction},
        {"mfence", {0x0f, 0xae, 0xf0}, Outcome::kUnknownInstruction},
        {"fxsave", {0x0f, 0xae, 0x07}, Outcome::kUnknownInstruction},
        // mov %rax, (%rdi); ldmxcsr (%rdi): of bits that MXCSR does not have.
        {"ldmxcsr_with_a_fault",
         {0x48, 0x89, 0x07, 0x0f, 0xae, 0x17},
         Outcome::kUnknownInstruction},
        // rt_sigprocmask, but no size of the mask.
        {"sigprocmask_of_another_size",
         {0xb8, 0x0e, 0x00, 0x00, 0x00, 0x0f, 0x05},
         Outcome::kUnknownInstruction},
        // The same with its size, to SIG_BLOCK what %rsi points to.
        {"sigprocmask_that_blocks_more",
         {0xb8, 0x0e, 0x00, 0x00, 0x00, 0x41, 0xba, 0x08, 0x00, 0x00, 0x00,
          0x31, 0xff, 0x0f, 0x05},
         Outcome::kUnknownInstruction},
        // To SIG_SETMASK, and store the old one.
        {"sigprocmask_that_does_both",
         {0xb8, 0x0e, 0x00, 0x00, 0x00, 0x41, 0xba, 0x08, 0x00, 0x00,
          0x00, 0x89, 0xfa, 0xbf, 0x02, 0x00, 0x00, 0x00, 0x0f, 0x05},
         Outcome::kUnknownInstruction},
        {"xchg_with_r8", {0x41, 0x90}, Outcome::kUnknownInstruction},
        {"rotate_by_none",
         {0x48, 0xc1, 0xc0, 0x00},
         Outcome::kUnknownInstruction},
        {"rotate_by_all",
         {0x48, 0xc1, 0xc0, 0x40},
         Outcome::kUnknownInstruction},
        {"sbb", {0x48, 0x19, 0xc8}, Outcome::kUnknownInstruction},
        {"adc", {0x48, 0x11, 0xc8}, Outcome::kUnknownInstruction},
        {"rcl", {0x48, 0xc1, 0xd0, 0x11}, Outcome::kUnknownInstruction},
        {"a_short_rotate", {0xc1, 0xc0, 0x11}, Outcome::kUnknownInstruction},
        {"lea_of_a_register", {0x8d, 0xc0}, Outcome::kUnknownInstruction},
        {"mov_of_eight_bytes",
         {0x48, 0xb8, 1, 2, 3, 4, 5, 6, 7, 8},
         Outcome::kUnknownInstruction},
        {"group_c7", {0xc7, 0xf8, 0, 0, 0, 0}, Outcome::kUnknownInstruction},
        {"neg", {0xf7, 0xd8, 0, 0, 0, 0}, Outcome::kUnknownInstruction},
        {"push_of_memory", {0xff, 0x37}, Outcome::kUnknownInstruction},
        {"jp", {0x48, 0x39, 0xd1, 0x7a, 0x01}, Outcome::kUnknownInstruction},
        {"flags_that_nothing_set", {0x74, 0x01}, Outcome::kUnknownFlags},
        // It also flips the bit.
        {"btc_of_a_number",
         {0x48, 0x0f, 0xba, 0x3f, 0x03},
         Outcome::kUnknownInstruction},
        {"btc", {0x48, 0x0f, 0xbb, 0x0f}, Outcome::kUnknownInstruction},
        {"a_short_bts", {0x0f, 0xab, 0xc8}, Outcome::kUnknownInstruction},
        // xadd %al, (%rdi) and cmpxchg %al, (%rdi)
        {"xadd_of_a_byte", {0x0f, 0xc0, 0x07}, Outcome::kUnknownInstruction},
        {"cmpxchg_of_a_byte", {0x0f, 0xb0, 0x07}, Outcome::kUnknownInstruction},
        {"cmpxchg_of_a_register",
         {0x0f, 0xb1, 0xc8},
         Outcome::kUnknownInstruction},
        // cmp $5, %ah, and cmp %al, %ah: nothing is written.
        {"cmpb_of_a_second_byte",
         {0x80, 0xfc, 0x05},
         Outcome::kUnknownInstruction},
        {"cmpb_of_a_second_byte_and_a_register",
         {0x38, 0xc4},
         Outcome::kUnknownInstruction},
        {"orb_of_a_second_byte", {0x08, 0x27}, Outcome::kUnknownInstruction},
        {"orb_to_a_register", {0x08, 0xc1}, Outcome::kUnknownInstruction},
        // inc %eax; setb %al, and the same with setbe
        {"a_carry_that_inc_left",
         {0xff, 0xc0, 0x0f, 0x92, 0xc0},
         Outcome::kUnknownFlags},
        {"a_carry_or_zero_after_inc",
         {0xff, 0xc0, 0x0f, 0x96, 0xc0},
         Outcome::kUnknownFlags},
        // A CPU refuses them: nothing is changed, or a register is, or what is
        // may not be locked.
        {"lock_cmp", {0xf0, 0x48, 0x39, 0x07}, Outcome::kUnknownInstruction},
        {"lock_add_to_a_register",
         {0xf0, 0x48, 0x03, 0x07},
         Outcome::kUnknownInstruction},
        {"lock_inc_of_a_register",
         {0xf0, 0xff, 0xc0},
         Outcome::kUnknownInstruction},
        {"lock_bt",
         {0xf0, 0x48, 0x0f, 0xa3, 0x0f},
         Outcome::kUnknownInstruction},
        {"lock_bts_of_a_register",
         {0xf0, 0x48, 0x0f, 0xab, 0xc8},
         Outcome::kUnknownInstruction},
        {"lock_mov", {0xf0, 0x48, 0x89, 0x07}, Outcome::kUnknownInstruction},
        {"bt_of_a_number_in_a_half",
         {0x0f, 0xba, 0x27, 0x03},
         Outcome::kUnknownInstruction},
        {"a_carry_that_nothing_set", {0x72, 0x01}, Outcome::kUnknownFlags},
        // bt %rcx, %rax; sete %al: only the carry is known.
        {"another_flag_after_bt",
         {0x48, 0x0f, 0xa3, 0xc8, 0x0f, 0x94, 0xc0},
         Outcome::kUnknownFlags},
        {"a_short_bt", {0x0f, 0xa3, 0xc8}, Outcome::kUnknownInstruction},
        // cmp %edx, %ecx, and then setb %ah, and setb (%rdi).
        {"setb_of_a_second_byte",
         {0x39, 0xd1, 0x0f, 0x92, 0xc4},
         Outcome::kUnknownInstruction},
        {"setb_of_memory",
         {0x39, 0xd1, 0x0f, 0x92, 0x07},
         Outcome::kUnknownInstruction},
        {"flags_after_a_rotate",
         {0x39, 0xd1, 0x48, 0xc1, 0xc0, 0x11, 0x74, 0x01},
         Outcome::kUnknownFlags},
        {"memory_that_is_not_there",
         {0x48, 0x8b, 0x87, 0x00, 0x10, 0x00, 0x00},
         Outcome::kNoSuchMemory},
        {"a_word_of_the_program",
         {0x48, 0x8b, 0x05, 0xf9, 0xff, 0xff, 0xff},
         Outcome::kNoSuchMemory},
        {"what_ends_after_the_program",
         {0x8b, 0x05, 0xfe, 0xff, 0xff, 0xff},
         Outcome::kNoSuchMemory},
        {"a_store_where_none_is",
         {0x48, 0x89, 0x87, 0x00, 0x10, 0x00, 0x00},
         Outcome::kNoSuchMemory},
        {"a_word_across_two", {0x48, 0x8b, 0x47, 0x04}, Outcome::kNoSuchMemory},
        {"a_half_across_two", {0x8b, 0x47, 0x02}, Outcome::kNoSuchMemory},
        // Not a MOV, and no memory: the first reason stays.
        {"two_reasons",
         {0xc7, 0x8f, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
         Outcome::kUnknownInstruction},
        {"no_end", {0xeb, 0xfe}, Outcome::kDone},
    }),
    CaseName());

}  // namespace
}  // namespace bedrock
