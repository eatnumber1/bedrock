// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof: none tried, as what a signal does to a process is the kernel's, and
// the handler is Abseil's. The provers read neither.

// The SIG* names: include-cleaner looks for them in <signal.h>, not
// <csignal>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the names' header.
#include <signal.h>
#include <sys/wait.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::testing::AllOf;
using ::testing::ContainsRegex;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::Matcher;
using ::testing::ResultOf;

// Runs init_probe_main.cc.
absl::StatusOr<ProgramRun> RunProbe(std::string what) {
  std::string probe = TestArgumentPath("probe");
  return RunProgram(probe, std::vector<std::string>{probe, std::move(what)},
                    Capture::kOutput);
}

Matcher<ProgramRun> Outputs(const Matcher<const std::string &> &output) {
  return Field("output", &ProgramRun::output, output);
}

// WTERMSIG, and 0 if the program exited with status 0.
Matcher<ProgramRun> EndedBy(int signal) {
  return Field("wait_status", &ProgramRun::wait_status,
               ResultOf(
                   "the signal",
                   [](int status) {
                     return WIFEXITED(status) ? -WEXITSTATUS(status)
                                              : WTERMSIG(status);
                   },
                   signal));
}

struct Failure {
  std::string what;  // init_probe_main.cc's argument
  int signal;
  std::string_view output;
};

NamedInput<Failure> Raised(std::string_view name, int signal) {
  return {.name = name,
          .input = {.what = absl::StrCat(signal),
                    .signal = signal,
                    .output = "PC: (.|\n)* main\n(.|\n)* _start\n"}};
}

class FailureTest : public ::testing::TestWithParam<NamedInput<Failure>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(FailureTest, WritesATraceAndEndsTheProgramAsItDid) {
  const Failure &failure = GetParam().input;
  ASSERT_OK_AND_ASSIGN(ProgramRun run, RunProbe(failure.what));
  EXPECT_THAT(run, AllOf(EndedBy(failure.signal),
                         Outputs(ContainsRegex(std::string(failure.output)))));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Failures, FailureTest,
    ::testing::Values(
        Raised("SEGV", SIGSEGV), Raised("BUS", SIGBUS), Raised("ILL", SIGILL),
        Raised("FPE", SIGFPE), Raised("ABRT", SIGABRT), Raised("TRAP", SIGTRAP),
        NamedInput<Failure>{"AUsedUpStack",
                            {"stack", SIGSEGV, "PC: .*UseStackUp"}},
        NamedInput<Failure>{"TwoThreadsAtOnce", {"two", SIGSEGV, "PC: "}}),
    CaseName());

TEST(InitTest, TerminationEndsTheProgramWithoutATrace) {
  ASSERT_OK_AND_ASSIGN(ProgramRun run, RunProbe(absl::StrCat(SIGTERM)));
  EXPECT_THAT(run, AllOf(EndedBy(SIGTERM), Outputs(IsEmpty())));
}

// As nohup(1) has SIGHUP.
TEST(InitTest, AnIgnoredTerminationStaysIgnored) {
  ASSERT_THAT(syscalls::sigaction(SIGTERM, SIG_IGN), IsOk());
  absl::StatusOr<ProgramRun> run = RunProbe(absl::StrCat(SIGTERM));
  ASSERT_THAT(syscalls::sigaction(SIGTERM, SIG_DFL), IsOk());
  ASSERT_THAT(run, IsOk());
  EXPECT_THAT(*run, AllOf(EndedBy(0), Outputs(IsEmpty())));
}

}  // namespace
}  // namespace bedrock
