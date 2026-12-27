// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// bedrock/subprocess.cc as it is, over the wrappers of bedrock/syscalls.cc and
// bedrock/syscalls_process.cc as they are, over the calls of a process that
// runs a program (process_stubs.cc). Proved of the parent, for each way out:
// - each descriptor that was made is closed, once, and none is used after;
// - the error is the errno of the call that failed the run. That of the wait
//   goes before the others, and a poll or a wait that a signal cuts short is
//   made again;
// - a child that was started is waited for, until waitpid(2) has its status or
//   an error. At that wait, and at a poll for the child's end alone, no end of
//   the child's is open here, nor the end that sends its input, nor, after a
//   failure, the one that reads its output;
// - a child that cannot be watched is killed;
// - the output is what was read from its own pair, in its order, and so is what
//   on_output is given. The input is sent on its own pair in its order, to its
//   end or until the child reads no more, and is then ended;
// - each signal that was read is sent on, once.
// What the child does is in subprocess_child_proof_test.cc.
//
// Not covered: runs of more polls, reads and waits than each test says, and
// what its Limits say does not fail there; reads of more than two bytes, input
// of more than two; the environment (an `environment`, or the caller's own);
// what the log says; that a waitpid(2) which fails for good leaves the child;
// an input that is empty; and these settings together: input with signals,
// signals with output_ends_with_child, and input and captured output with
// output_ends_with_child.
#include <array>
#include <cstddef>
#include <string>
#include <string_view>

#include "absl/status/statusor.h"
#include "bedrock/fd.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls_proof/processes.h"

namespace bedrock {
namespace {

// What the caller's callback got of the output.
struct Watcher {
  void operator()(std::string_view piece) {
    EXPECT_FALSE(piece.empty());
    for (size_t i = 0; i < piece.size(); ++i) {
      EXPECT_EQ(piece[i], g_processes.output[seen + i]);
    }
    seen += piece.size();
  }
  size_t seen = 0;
};

constexpr int kThreeTimes = 3;

struct Limits {
  int polls = 0;
  int reads = 0;
  int waits = 1;
  int bytes = 2;
  // What may fail beside the calls that always may.
  bool closes = false;
  bool polled = false;
  bool signals = false;
  bool wait = false;
};

// Where the setting is, zeroed: RunProgram copies an absent option whole, and
// crux reads no byte that was never written.
alignas(ProgramSetting) std::array<char, sizeof(ProgramSetting)> g_room = {};

ProgramSetting &Start(Limits limits) {
  g_processes = {};
  g_processes.most_polls = limits.polls;
  g_processes.most_reads = limits.reads;
  g_processes.most_waits = limits.waits;
  g_processes.most_bytes = limits.bytes;
  g_processes.polls_fail = limits.polled;
  g_processes.signals_fail = limits.signals;
  g_processes.wait_fails = limits.wait;
  g_processes.closes_fail = limits.closes && Either("closes fail");
  return *new (g_room.data()) ProgramSetting{.replace_environment = true};
}

void ExpectOutput(std::string_view output) {
  EXPECT_EQ(output.size(), g_processes.output_size);
  if (output.size() != g_processes.output_size) return;
  for (size_t i = 0; i < output.size(); ++i) {
    EXPECT_EQ(output[i], g_processes.output[i]);
  }
}

absl::StatusOr<ProgramRun> Run(Capture capture, const ProgramSetting &setting) {
  // The output's pair is made before the input's: the child's test has the
  // other end of each.
  int next = kFirstDescriptor;
  if (capture != Capture::kNothing) {
    g_processes.output_end = next;
    next += 2;
  }
  if (setting.input.has_value()) g_processes.input_end = next;
  absl::StatusOr<ProgramRun> run = RunProgram("p", {}, capture, setting);
  EXPECT_EQ(g_processes.left_open, 0);
  EXPECT_EQ(StatusToErrno(run.status()), g_processes.failure);
  EXPECT_EQ(g_processes.waited, g_processes.forked);
  EXPECT_EQ(g_processes.killed, g_processes.to_kill);
  if (run.ok()) {
    EXPECT_EQ(run->wait_status, g_processes.wait_status);
    ExpectOutput(run->output);
  }
  return run;
}

PROOF(SubprocessProofTest, ReadsAll) {
  constexpr int kReads = 4;
  Start({.reads = kReads});
  g_processes.made = 1;
  g_processes.open[0] = true;
  g_processes.output_end = kFirstDescriptor;
  BorrowedFd fd(kFirstDescriptor);
  absl::StatusOr<std::string> run = ReadAll(fd.get());
  EXPECT_EQ(StatusToErrno(run.status()), g_processes.failure);
  if (run.ok()) {
    EXPECT_TRUE(g_processes.output_ended);
    ExpectOutput(*run);
  }
  SOMETIMES(run.ok());
  SOMETIMES(!run.ok());
}

PROOF(SubprocessProofTest, Waits) {
  absl::StatusOr<ProgramRun> run =
      Run(Capture::kNothing, Start({.waits = kThreeTimes, .wait = true}));
  SOMETIMES(run.ok());
  SOMETIMES(!run.ok());
}

PROOF(SubprocessProofTest, ReadsTheOutput) {
  ProgramSetting &setting = Start(
      {.polls = kThreeTimes, .reads = kThreeTimes, .bytes = 1, .polled = true});
  Watcher watcher;
  setting.on_output = watcher;
  absl::StatusOr<ProgramRun> run = Run(Capture::kOutput, setting);
  EXPECT_EQ(watcher.seen, g_processes.output_size);
  if (run.ok()) EXPECT_TRUE(g_processes.output_ended);
  bool read_in_pieces = run.ok() && g_processes.output_size == 2;
  SOMETIMES(read_in_pieces);
}

PROOF(SubprocessProofTest, SendsTheInput) {
  ProgramSetting &setting = Start({.polls = 2, .polled = true, .wait = true});
  g_processes.input = "ab";
  setting.input = g_processes.input;
  absl::StatusOr<ProgramRun> run = Run(Capture::kNothing, setting);
  if (run.ok() && !g_processes.child_reads_no_more) {
    EXPECT_EQ(g_processes.sent, 2);
  }
  bool sent_in_pieces =
      run.ok() && g_processes.sent == 2 && g_processes.polls == 2;
  SOMETIMES(sent_in_pieces);
}

PROOF(SubprocessProofTest, SendsAndReads) {
  ProgramSetting &setting = Start({.polls = 2, .reads = 1, .bytes = 1});
  g_processes.input = "a";
  setting.input = g_processes.input;
  absl::StatusOr<ProgramRun> run = Run(Capture::kStdout, setting);
  if (run.ok()) EXPECT_TRUE(g_processes.output_ended);
  bool sent_and_read =
      run.ok() && g_processes.sent == 1 && g_processes.polls == 1;
  SOMETIMES(sent_and_read);
}

PROOF(SubprocessProofTest, ReadsToTheChildsEnd) {
  ProgramSetting &setting =
      Start({.polls = 2, .reads = 2, .bytes = 1, .polled = true});
  setting.output_ends_with_child = true;
  absl::StatusOr<ProgramRun> run = Run(Capture::kStdout, setting);
  if (run.ok()) EXPECT_TRUE(g_processes.output_ended);
  bool read_after_the_end =
      run.ok() && g_processes.output_size == 1 && g_processes.polls == 1;
  SOMETIMES(read_after_the_end);
}

PROOF(SubprocessProofTest, SendsToTheChildsEnd) {
  ProgramSetting &setting = Start({.polls = 2, .closes = true});
  g_processes.input = "a";
  setting.input = g_processes.input;
  setting.output_ends_with_child = true;
  absl::StatusOr<ProgramRun> run = Run(Capture::kNothing, setting);
  bool ended_before_the_input =
      run.ok() && g_processes.sent == 0 && g_processes.polls == 1;
  SOMETIMES(ended_before_the_input);
}

PROOF(SubprocessProofTest, ForwardsSignals) {
  ProgramSetting &setting =
      Start({.polls = 2, .polled = true, .signals = true});
  BorrowedFd signals(kSignalFd);
  setting.forwarded_signals = &signals.get();
  absl::StatusOr<ProgramRun> run = Run(Capture::kNothing, setting);
  EXPECT_EQ(g_processes.signals, 0);
  bool sent_on = run.ok() && g_processes.sent_on == 1;
  SOMETIMES(sent_on);
}

PROOF(SubprocessProofTest, ForwardsAndReads) {
  ProgramSetting &setting = Start({.polls = 2, .reads = 1, .bytes = 1});
  BorrowedFd signals(kSignalFd);
  setting.forwarded_signals = &signals.get();
  absl::StatusOr<ProgramRun> run = Run(Capture::kStdout, setting);
  EXPECT_EQ(g_processes.signals, 0);
  bool sent_on = run.ok() && g_processes.sent_on == 1 && g_processes.polls == 2;
  SOMETIMES(sent_on);
}

}  // namespace
}  // namespace bedrock
