// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Built without frame pointers, as a release is.
//
// No proof: none tried, as the provers read LLVM's text, which has no stack
// pointer and no unwind tables. Those are of the machine code, and libunwind
// reads them.
#include "bedrock/stack_unwinder.h"

#include <link.h>
#include <malloc.h>
// The POSIX names of signals: include-cleaner looks for them in <signal.h>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the names' header.
#include <signal.h>
#include <sys/ucontext.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/debugging/failure_signal_handler.h"
#include "absl/debugging/stacktrace.h"
#include "absl/debugging/symbolize.h"
#include "absl/functional/function_ref.h"
#include "absl/log/check.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::AllOf;
using ::testing::Contains;
using ::testing::ContainsRegex;
using ::testing::ElementsAre;
using ::testing::Ge;
using ::testing::Gt;
using ::testing::HasSubstr;
using ::testing::KilledBySignal;
using ::testing::Lt;
using ::testing::Not;

constexpr int kSmallFrame = 1000;
constexpr int kLargeFrame = 10000;
constexpr size_t kLongestName = 200;
constexpr size_t kMostFrames = 100;

// None of these ends in a jump to the next, which would leave it out of the
// trace.
ABSL_ATTRIBUTE_NOINLINE ABSL_ATTRIBUTE_NO_TAIL_CALL int Innermost(
    absl::FunctionRef<void()> visit) {
  visit();
  return 1;
}

ABSL_ATTRIBUTE_NOINLINE ABSL_ATTRIBUTE_NO_TAIL_CALL int WithLargeFrame(
    absl::FunctionRef<void()> visit) {
  std::array<char, kLargeFrame> large = {};
  volatile size_t used = 0;  // or the compiler leaves `large` out
  large[used] = 1;
  return Innermost(visit) + large[used];
}

ABSL_ATTRIBUTE_NO_TAIL_CALL int InCallback(dl_phdr_info *absl_nonnull /*info*/,
                                           size_t /*size*/,
                                           void *absl_nonnull visit) {
  return WithLargeFrame(*static_cast<absl::FunctionRef<void()> *>(visit));
}

// Calls `visit` once, below functions of ours and one of libc, which holds the
// lock that the unwinder of a static program takes, too.
ABSL_ATTRIBUTE_NOINLINE ABSL_ATTRIBUTE_NO_TAIL_CALL int Outermost(
    absl::FunctionRef<void()> visit) {
  return dl_iterate_phdr(InCallback, &visit);
}

constexpr char kCallers[] =
    "Innermost(.|\n)*WithLargeFrame(.|\n)*InCallback(.|\n)*"
    "dl_iterate_phdr(.|\n)*Outermost(.|\n)* main\n(.|\n)* _start\n";

struct Trace {
  std::array<void *, kMostFrames> pcs = {};
  std::array<int, kMostFrames> sizes = {};
  int depth = 0;
  int dropped = -1;
  size_t allocated = 0;
  uintptr_t interrupted_pc = 0;
};

// Gives the depth, too, so that its caller has something left to do and does
// not end in a jump to it.
ABSL_ATTRIBUTE_NOINLINE int Take(Trace &trace, int most_frames,
                                 const void *absl_nullable context) {
  size_t allocated_before = mallinfo2().uordblks;
  int depth = absl::GetStackFramesWithContext(
      trace.pcs.data(), trace.sizes.data(), most_frames, /*skip_count=*/1,
      context, &trace.dropped);
  trace.allocated = mallinfo2().uordblks - allocated_before;
  return depth;
}

std::string NameOf(const void *absl_nonnull pc) {
  std::array<char, kLongestName> name = {};
  return absl::Symbolize(pc, name.data(), name.size()) ? name.data() : "";
}

class StackUnwinderTest : public ::testing::Test {
 protected:
  StackUnwinderTest() {
    absl::InitializeSymbolizer("/proc/self/exe");
    UnwindStacksByTables();
  }
};

TEST_F(StackUnwinderTest, GivesTheSizesOfTheFramesThatFitAndAllocatesNothing) {
  constexpr int kFew = 4;
  Trace trace;
  Outermost([&] { trace.depth = Take(trace, kFew, nullptr); });
  ASSERT_EQ(trace.depth, kFew);
  EXPECT_GE(trace.dropped, 1);
  EXPECT_EQ(trace.allocated, 0);
  // The first is the lambda's.
  EXPECT_THAT(NameOf(trace.pcs[1]), HasSubstr("Innermost"));
  EXPECT_THAT(NameOf(trace.pcs[2]), HasSubstr("WithLargeFrame"));
  EXPECT_THAT(NameOf(trace.pcs[3]), HasSubstr("InCallback"));
  EXPECT_THAT(std::span(trace.sizes).subspan(1, 3),
              ElementsAre(AllOf(Gt(0), Lt(kSmallFrame)),
                          AllOf(Ge(kLargeFrame), Lt(kLargeFrame + kSmallFrame)),
                          AllOf(Gt(0), Lt(kSmallFrame))));
}

Trace &TraceOfTheSignal() {
  static Trace trace;
  return trace;
}

// <signal.h> has siginfo_t; include-cleaner does not know it.
// NOLINTNEXTLINE(misc-include-cleaner)
void TakeInHandler(int /*signal*/, siginfo_t *absl_nullable /*info*/,
                   void *absl_nullable context) {
  Trace &trace = TraceOfTheSignal();
  trace.depth = Take(trace, kMostFrames, context);
  trace.interrupted_pc = static_cast<uintptr_t>(
      static_cast<const ucontext_t *>(context)->uc_mcontext.gregs[REG_RIP]);
}

TEST_F(StackUnwinderTest, LeavesOutTheFunctionThatASignalInterrupted) {
  struct sigaction action = {};
  action.sa_sigaction = TakeInHandler;
  action.sa_flags = SA_SIGINFO;
  ASSERT_EQ(sigaction(SIGUSR1, &action, nullptr), 0);
  ASSERT_EQ(raise(SIGUSR1), 0);
  const Trace &trace = TraceOfTheSignal();
  EXPECT_EQ(trace.dropped, 0);
  std::vector<std::string> names;
  names.reserve(kMostFrames);
  for (const void *pc :
       std::span(trace.pcs).first(static_cast<size_t>(trace.depth))) {
    EXPECT_NE(reinterpret_cast<uintptr_t>(pc), trace.interrupted_pc);
    names.push_back(NameOf(pc));
  }
  EXPECT_THAT(names, Contains("main"));
}

// Nothing is mapped there.
template <typename T>
T *absl_nonnull BadAddress() {
  volatile uintptr_t address = alignof(T);
  // NOLINTNEXTLINE(performance-no-int-to-ptr): an address that nothing has.
  return reinterpret_cast<T *>(address);
}

// Calls nothing, so it may keep its variables below the stack pointer.
ABSL_ATTRIBUTE_NOINLINE int FaultInLeaf(
    const volatile int *absl_nonnull address) {
  return *address;
}

// Reads the address in the first instruction after the one that makes room for
// `large`, which is where a new row of the unwind tables begins. A stack
// protector would come first.
ABSL_ATTRIBUTE_NOINLINE __attribute__((no_stack_protector)) int FaultAtNewRow(
    const volatile int *absl_nonnull address) {
  int read = *address;
  std::array<volatile char, kSmallFrame> large = {};
  large[static_cast<size_t>(read)] = 1;
  return large[0];
}

// The trap is two bytes, the function's last, and a row of their own.
ABSL_ATTRIBUTE_NOINLINE __attribute__((no_stack_protector)) int TrapAtEnd(
    size_t index) {
  std::array<volatile char, kSmallFrame> large = {};
  large[index] = 1;
  if (large[0] == 1) __builtin_trap();
  return large[1];
}

// One byte, and so its last: an instruction that only the kernel may run.
ABSL_ATTRIBUTE_NOINLINE __attribute__((naked)) void HaltAlone() {
  __asm__("hlt");
}

[[noreturn]] void CheckCase() { CHECK(false) << "on purpose"; }
void LeafCase() { FaultInLeaf(BadAddress<int>()); }
void NewRowCase() { FaultAtNewRow(BadAddress<int>()); }
void EndCase() { TrapAtEnd(0); }
void LibcCase() { (void)std::ungetc('x', BadAddress<std::FILE>()); }

struct Crash {
  absl::FunctionRef<void()> crash;
  int signal;
  // What is there once, before the callers.
  std::string_view first;
};

class CrashTest : public StackUnwinderTest,
                  public ::testing::WithParamInterface<NamedInput<Crash>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(CrashTest, WritesEachCallerDownToTheStart) {
  const Crash &crash = GetParam().input;
  std::string twice = absl::StrCat(crash.first, "(.|\n)*", crash.first);
  auto fail = [&] {
    // A failed CHECK writes its trace without the handler.
    if (crash.signal != SIGABRT) absl::InstallFailureSignalHandler({});
    crash.crash();
  };
  // gtest's EXPECT_EXIT expands to an unbraced if.
  // NOLINTNEXTLINE(readability-inconsistent-ifelse-braces)
  EXPECT_EXIT(
      Outermost(fail), KilledBySignal(crash.signal),
      AllOf(ContainsRegex(absl::StrCat(crash.first, "(.|\n)*", kCallers)),
            Not(ContainsRegex(twice))));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Crashes, CrashTest,
    ::testing::Values(
        NamedInput<Crash>{"Check", {CheckCase, SIGABRT, "Check failed: false"}},
        NamedInput<Crash>{"Leaf", {LeafCase, SIGSEGV, "FaultInLeaf"}},
        NamedInput<Crash>{"NewRow", {NewRowCase, SIGSEGV, "FaultAtNewRow"}},
        NamedInput<Crash>{"End", {EndCase, SIGILL, "TrapAtEnd"}},
        NamedInput<Crash>{"OneByte", {HaltAlone, SIGSEGV, "HaltAlone"}},
        NamedInput<Crash>{"Libc", {LibcCase, SIGSEGV, "ungetc"}}),
    CaseName());

}  // namespace
}  // namespace bedrock
