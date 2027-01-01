// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/machine_code/testonly/real_cpu.h"

#include <sys/mman.h>
#include <sys/ptrace.h>
#include <sys/types.h>
#include <sys/user.h>
// include-cleaner looks for the SIG* macros in <signal.h>, not <csignal>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros' header
#include <signal.h>
#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WIFSTOPPED here
#include <xmmintrin.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/fd.h"
#include "bedrock/machine_code/glibc_code.h"
#include "bedrock/machine_code/jump_scene.h"
#include "bedrock/machine_code/x86_64.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/syscalls_extra.h"

namespace bedrock {
namespace {

// chosen: more than any region has.
constexpr size_t kPage = 4096;
// chosen: more than any C library is long.
constexpr size_t kProgramBytes = size_t{1} << 24;

// What the pages after the program are for.
enum class Page : uint8_t { kBuffer, kHere, kThere, kThread, kGuard, kPages };
constexpr size_t StartOf(Page page) {
  return kProgramBytes + (static_cast<size_t>(page) * kPage);
}
constexpr size_t kBytes = StartOf(Page::kPages);

// The registers of `from`, by their numbers in an instruction.
// NOLINTNEXTLINE(google-runtime-int): the type that <sys/user.h> gives them
std::array<unsigned long long *absl_nonnull, kRegisters> Numbered(
    user_regs_struct &from) {
  return {&from.rax, &from.rcx, &from.rdx, &from.rbx, &from.rsp, &from.rbp,
          &from.rsi, &from.rdi, &from.r8,  &from.r9,  &from.r10, &from.r11,
          &from.r12, &from.r13, &from.r14, &from.r15};
}

// The bits of the flags register (AMD64 Architecture Programmer's Manual,
// volume 1, 3.1.4).
enum class Flag : uint64_t {
  kCarry = 1U << 0,
  kZero = 1U << 6,
  kSign = 1U << 7,
  kTrap = 1U << 8,
  kOverflow = 1U << 11,
};
uint64_t BitIf(bool set, Flag flag) {
  return set ? static_cast<uint64_t>(flag) : 0;
}

uint64_t Word(const Flags &flags) {
  return BitIf(flags.carry, Flag::kCarry) | BitIf(flags.zero, Flag::kZero) |
         BitIf(flags.sign, Flag::kSign) |
         BitIf(flags.overflow, Flag::kOverflow);
}

}  // namespace

absl::StatusOr<RealCpu> RealCpu::Start() {
  FileDescriptor none;
  ASSIGN_OR_RETURN(
      void *start,
      syscalls::mmap(nullptr, kBytes, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_SHARED | MAP_ANONYMOUS, none, 0));
  std::span<uint64_t> words =
      SpanOf(static_cast<uint64_t *>(start), kBytes / kWordBytes);
  ASSIGN_OR_RETURN(pid_t pid, syscalls::fork());
  if (pid == 0) {
    // This process may have set flags of what its calculations met.
    _mm_setcsr(kNewMxcsr);
    bool ok = Ptrace(PTRACE_TRACEME, 0).ok() &&
              syscalls::kill(syscalls::getpid(), SIGSTOP).ok();
    syscalls::_exit(ok ? 0 : 1);
  }
  RealCpu cpu(words, pid);
  RETURN_IF_ERROR(syscalls::waitpid(pid, nullptr, 0).status());
  return cpu;
}

RealCpu::~RealCpu() {
  if (pid_ == 0) return;
  LogIfFailed(syscalls::kill(pid_, SIGKILL), "a child that is told by ptrace");
  LogIfFailed(syscalls::waitpid(pid_, nullptr, 0), "the end of that child");
  LogIfFailed(syscalls::munmap(words_.data(), kBytes), "its memory");
}

Addresses RealCpu::addresses() const {
  auto start = reinterpret_cast<uint64_t>(words_.data());
  return {.program = start,
          .buffer = start + StartOf(Page::kBuffer),
          .here = start + StartOf(Page::kHere),
          .there = start + StartOf(Page::kThere),
          .thread = start + StartOf(Page::kThread),
          .guard = start + StartOf(Page::kGuard)};
}

std::span<uint64_t> RealCpu::WordsOf(const Region &region) const {
  return words_.subspan((region.base - addresses().program) / kWordBytes,
                        region.words.size());
}

absl::Status RealCpu::SetRegisters(const Cpu &cpu) const {
  ASSIGN_OR_RETURN(user_regs_struct registers, PtraceGetRegisters(pid_));
  for (size_t i = 0; i < kRegisters; ++i) {
    *Numbered(registers).at(i) = cpu.registers.at(i);
  }
  registers.rip = cpu.rip;
  registers.fs_base = cpu.fs_base;
  // No system call to begin again.
  registers.orig_rax = ~0ULL;
  return PtraceSetRegisters(pid_, registers);
}

absl::Status RealCpu::StepOnce() const {
  RETURN_IF_ERROR(Ptrace(PTRACE_SINGLESTEP, pid_));
  int status = 0;
  RETURN_IF_ERROR(syscalls::waitpid(pid_, &status, 0).status());
  if (WIFSTOPPED(status) && WSTOPSIG(status) == SIGTRAP) {
    return absl::OkStatus();
  }
  return InternalErrorBuilder() << "the CPU did not run it: " << status;
}

absl::Status RealCpu::Compare(std::span<const Region> regions,
                              const Cpu &cpu) const {
  ASSIGN_OR_RETURN(user_regs_struct real, PtraceGetRegisters(pid_));
  if (real.rip != cpu.rip) {
    return InternalErrorBuilder() << "rip is " << real.rip;
  }
  for (size_t i = 0; i < kRegisters; ++i) {
    if (*Numbered(real).at(i) == cpu.registers.at(i)) continue;
    return InternalErrorBuilder()
           << "register " << i << " is " << *Numbered(real).at(i) << ", not "
           << cpu.registers.at(i);
  }
  uint64_t flags = real.eflags & Word({.known = true,
                                       .carry = true,
                                       .zero = true,
                                       .sign = true,
                                       .overflow = true});
  if (!cpu.flags.known) flags &= Word({.carry = cpu.flags.carry_known});
  if ((cpu.flags.known || cpu.flags.carry_known) && flags != Word(cpu.flags)) {
    return InternalErrorBuilder()
           << "the flags are " << flags << ", not " << Word(cpu.flags);
  }
  for (const Region &region : regions) {
    auto [real_word, word] =
        std::ranges::mismatch(WordsOf(region), region.words);
    if (word == region.words.end()) continue;
    return InternalErrorBuilder()
           << "the memory at " << region.base << " has "
           << absl::StrFormat("%#x, not %#x, in word %d", *real_word, *word,
                              word - region.words.begin());
  }
  return absl::OkStatus();
}

absl::StatusOr<Outcome> RealCpu::RunBoth(const GlibcCode &glibc, Memory &memory,
                                         Cpu &cpu) {
  Addresses at = addresses();
  for (const Code &code : glibc.code) {
    std::ranges::copy(
        std::as_bytes(code.bytes),
        std::as_writable_bytes(words_).subspan(code.offset).begin());
  }
  std::array<Region, kRegions> regions = memory.At(at, glibc);
  for (const Region &region : regions) {
    std::ranges::copy(region.words, WordsOf(region).begin());
  }
  RETURN_IF_ERROR(SetRegisters(cpu));
  Program program = {.base = at.program, .code = glibc.code};
  for (size_t i = 0; i < kMostSteps; ++i) {
    uint64_t from = cpu.rip - at.program;
    ASSIGN_OR_RETURN(user_regs_struct before, PtraceGetRegisters(pid_));
    // The CPU still has the flag for a single step then.
    cpu.after_syscall = before.eflags | static_cast<uint64_t>(Flag::kTrap);
    Outcome outcome = Step(program, regions, cpu);
    if (outcome != Outcome::kDone) return outcome;
    RETURN_IF_ERROR(StepOnce()) << "at " << from;
    RETURN_IF_ERROR(Compare(regions, cpu)) << "after " << from;
  }
  return Outcome::kDone;
}

}  // namespace bedrock
