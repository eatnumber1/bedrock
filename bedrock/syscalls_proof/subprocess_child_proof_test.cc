// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The child of bedrock/subprocess.cc's RunProgram, as subprocess_proof_test.cc
// has the parent. Proved, whatever call fails:
// - the program runs only when each step before it was made and none failed:
//   its streams, the directory, no signal blocked, the groups, the group and
//   the user, and then the kill when the caller ends, which is still there. The
//   directory is entered before the first step to another user, and those are
//   made in this order;
// - the child ends with 126 when a stream of its could not be redirected, else
//   with 127 when the program did not run, and in no other way: it never
//   returns to RunProgram's caller.
//
// Not covered: the program's arguments and environment, which are none here;
// the order of the other steps; and a caller whose own first three descriptors
// are not all open. An end of a pair can then be one of the three already, and
// dup2(2) of a descriptor onto itself leaves its O_CLOEXEC, so that the program
// starts without that stream.
#include "absl/status/statusor.h"
#include "bedrock/fd.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls_proof/processes.h"

namespace bedrock {
namespace {

// What the setting asks of the child.
struct Expected {
  bool every_step = false;
  ChildStreams streams;
};
Expected g_expected;

// The statuses that subprocess.h gives a child with no program.
constexpr int kNotRedirected = 126;
constexpr int kNotExecuted = 127;

void CheckRuns() {
  EXPECT_FALSE(g_processes.not_redirected);
  EXPECT_FALSE(g_processes.refused);
  EXPECT_EQ(g_processes.streams.input, g_expected.streams.input);
  EXPECT_EQ(g_processes.streams.output, g_expected.streams.output);
  EXPECT_EQ(g_processes.streams.error, g_expected.streams.error);
  EXPECT_EQ(g_processes.entered, g_expected.every_step);
  EXPECT_EQ(g_processes.unblocked, g_expected.every_step);
  IdentityStep last = g_expected.every_step ? IdentityStep::kCallerIsThere
                                            : IdentityStep::kNone;
  EXPECT_TRUE(g_processes.identity == last);
}

void CheckEnds(int status) {
  int expected = g_processes.not_redirected ? kNotRedirected : kNotExecuted;
  EXPECT_EQ(status, expected);
  EXPECT_TRUE(g_processes.not_redirected || g_processes.refused);
  SOMETIMES(status == kNotRedirected);
  SOMETIMES(status == kNotExecuted);
}

void StartInTheChild(const Expected &expected, const ChildChecks &checks) {
  g_processes = {};
  g_processes.child = true;
  g_processes.checks = &checks;
  g_expected = expected;
}

PROOF(SubprocessChildProofTest, EveryStep) {
  // The input's pair is made after the output's.
  constexpr int kOutputEnd = kFirstDescriptor + 1;
  constexpr int kInputEnd = kOutputEnd + 2;
  ChildChecks checks{.runs = CheckRuns, .ends = CheckEnds};
  StartInTheChild({.every_step = true,
                   .streams = {.input = kInputEnd,
                               .output = kOutputEnd,
                               .error = kOutputEnd}},
                  checks);
  BorrowedFd signals(kSignalFd);
  absl::StatusOr<ProgramRun> run = RunProgram(
      "p", {}, Capture::kOutput,
      {.directory = "d",
       .replace_environment = true,
       .input = "a",
       .forwarded_signals = &signals.get(),
       .credentials = ChildCredentials{.uid = kChildUid, .gid = kChildGid},
       .die_with_caller = true});
  // Only a pair that could not be made comes back, and no child.
  EXPECT_FALSE(run.ok());
  EXPECT_FALSE(g_processes.forked);
}

PROOF(SubprocessChildProofTest, NoStepUnasked) {
  ChildChecks checks{.runs = CheckRuns, .ends = CheckEnds};
  StartInTheChild({.streams = {.output = kFirstDescriptor + 1}}, checks);
  absl::StatusOr<ProgramRun> run =
      RunProgram("p", {}, Capture::kStdout, {.replace_environment = true});
  EXPECT_FALSE(run.ok());
  EXPECT_FALSE(g_processes.forked);
}

}  // namespace
}  // namespace bedrock
