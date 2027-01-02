// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/shared_memory.h"

// include-cleaner looks for WIFEXITED in <stdlib.h>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros' header
#include <stdlib.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "absl/functional/any_invocable.h"
#include "absl/functional/function_ref.h"
#include "absl/log/check.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/synchronization/notification.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/shared_names.h"
#include "bedrock/testonly/shared_record.h"
#include "bedrock/testonly/shared_trace.h"
#include "bedrock/testonly/synthetic_cpu.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/testonly/trace_accesses.h"
#include "bedrock/thread.h"
#include "bedrock/whole_file.h"
#include "gtest/gtest.h"
#include "valgrind.h"

namespace bedrock {
namespace {

// The arguments that tell the program which pair is compared in it, and which
// thread is the first. Not set in the test that valgrind did not start.
constexpr std::string_view kPair = "shared_memory_pair";
constexpr std::string_view kFirstThread = "shared_memory_first_thread";
// The pair that PrintSharedMemory compares, which shared_memory_guest.bzl sets.
constexpr std::string_view kPrintedPair = "shared_memory_printed_pair";
// The files' paths, which the .bzl files set.
constexpr std::string_view kValgrind = "valgrind";
constexpr std::string_view kLackey = "lackey";

// Each is the first in one order.
constexpr int kThreads = kOrders;
// The turns of both threads. chosen: enough for caches that fill at the second
// use, and for memory that one thread gives back to go to the other.
constexpr size_t kTurns = 12;

// Writes a mark of shared_trace.h into valgrind's log. valgrind.h has functions
// that say of themselves that they are not used, and that format as printf(3)
// does. The marks are literals, so a NUL ends them.
// NOLINTBEGIN(cppcoreguidelines-pro-type-vararg,cppcoreguidelines-pro-type-cstyle-cast,bugprone-suspicious-stringview-data-usage)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-format-attr-call"
#pragma clang diagnostic ignored "-Wused-but-marked-unused"
void Say(std::string_view mark) { VALGRIND_PRINTF("%s\n", mark.data()); }
#pragma clang diagnostic pop
// NOLINTEND(cppcoreguidelines-pro-type-vararg,cppcoreguidelines-pro-type-cstyle-cast,bugprone-suspicious-stringview-data-usage)

// Lets the other threads come to where they sleep, so that nothing of them runs
// within a request. The one that had the last turn has yet to begin its wait.
// It makes fewer system calls until then than this, and valgrind, where one
// thread runs at a time, hands over at each to the one that waits longest
// (--fair-sched). So this is no matter of time.
void YieldToOthers() {
  constexpr int kSystemCalls = 16;
  for (int i = 0; i < kSystemCalls; ++i) std::this_thread::yield();
}

// Has valgrind run this test for `pair`, with `first_thread` first. `temporary`
// is a directory for its files.
absl::StatusOr<SharedBytes> Trace(std::string_view pair, size_t first_thread,
                                  std::string_view temporary) {
  std::string directory = absl::StrCat(temporary, "/", pair, ".", first_thread);
  RETURN_IF_ERROR(MakeDirectory(directory));
  ASSIGN_OR_RETURN(std::string program, syscalls::readlink("/proc/self/exe"));
  std::string log = absl::StrCat(directory, "/log");
  std::string valgrind = TestArgument(kValgrind);
  std::string lackey = TestArgument(kLackey);
  const ::testing::TestInfo &test =
      *::testing::UnitTest::GetInstance()->current_test_info();
  std::vector<std::string> argv = {
      valgrind, "--tool=lackey", "--trace-mem=yes", "--basic-counts=no",
      // YieldToOthers needs it.
      "--fair-sched=yes",
      // The stacks are for SharedTrace, which reads the addresses alone.
      "--demangle=no", "--read-inline-info=no",
      // chosen: deep enough to come from malloc to the class that wants it.
      "--num-callers=40", absl::StrCat("--log-file=", log), program,
      absl::StrCat("--gtest_filter=", test.test_suite_name(), ".", test.name()),
      absl::StrCat("--", kPair, "=", pair),
      absl::StrCat("--", kFirstThread, "=", first_thread)};
  std::vector<std::pair<std::string, std::string>> variables = {
      {"VALGRIND_LIB", lackey.substr(0, lackey.rfind('/'))},
      {"TEST_TMPDIR", directory}};
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(valgrind, argv, Capture::kOutput,
                                              {.environment = variables,
                                               .replace_environment = true}));
  if (!WIFEXITED(run.wait_status) || WEXITSTATUS(run.wait_status) != 0) {
    return InternalErrorBuilder() << pair << ": " << run.output;
  }
  ASSIGN_OR_RETURN(std::string text, ReadFileToString(log));
  // A guest's disk has no room for many.
  RemoveAll(directory);
  SharedTrace trace;
  for (std::string_view line : absl::StrSplit(text, '\n')) trace.Read(line);
  return std::move(trace).Shared();
}

absl::StatusOr<SharedRecord> Record(std::string_view pair,
                                    std::string_view temporary) {
  SharedRecord record;
  record.pair = pair;
  for (size_t first_thread = 0; first_thread < kOrders; ++first_thread) {
    ASSIGN_OR_RETURN(record.orders.at(first_thread),
                     Trace(pair, first_thread, temporary));
  }
  return record;
}

// Whether valgrind started this test to see a pair. `run` was called with it
// then, and there is nothing more to do.
bool IsTraced(absl::FunctionRef<void(std::string_view)> run) {
  std::optional<std::string> pair = FindTestArgument(kPair);
  if (!pair.has_value()) return false;
  EXPECT_EQ(SyntheticCpu(), kValgrindCpu)
      << "the list is that of another CPU: has this host no AVX2?";
  run(*pair);
  return true;
}

// The request of `thread` once more, as one of the two that are compared.
void AnswerMarked(int thread, absl::AnyInvocable<void()> &request) {
  YieldToOthers();
  TraceAccesses(true);
  Say(thread == 0 ? kFirstRequest : kSecondRequest);
  request();
  Say(kRequestEnd);
  TraceAccesses(false);
}

}  // namespace

void AnswerInTurn(absl::FunctionRef<absl::AnyInvocable<void()>(int)> make) {
  std::optional<std::string> first = FindTestArgument(kFirstThread);
  if (!first.has_value()) FAIL() << "not within ExpectSharedMemory's run";
  int first_thread = *first == "0" ? 0 : 1;
  // Each begins a turn. The last begins none, and is the end.
  std::array<absl::Notification, kTurns + 1> begins;
  auto answer = [&](int thread) {
    auto turn = static_cast<size_t>((thread + first_thread) % kThreads);
    begins.at(turn).WaitForNotification();
    absl::AnyInvocable<void()> request = make(thread);
    for (; turn + kThreads < kTurns; turn += kThreads) {
      request();
      begins.at(turn + 1).Notify();
      begins.at(turn + kThreads).WaitForNotification();
    }
    AnswerMarked(thread, request);
    begins.at(turn + 1).Notify();
    begins.back().WaitForNotification();
  };
  std::vector<Thread> threads;
  for (int thread = 0; thread < kThreads; ++thread) {
    absl::StatusOr<Thread> started =
        Thread::Start({.name = absl::StrCat("request", thread)},
                      [&answer, thread] { answer(thread); });
    // The other would wait for it forever.
    CHECK_OK(started);
    threads.push_back(*std::move(started));
  }
  begins.front().Notify();
}

void ExpectSharedMemory(std::span<const std::string_view> pairs,
                        absl::FunctionRef<void(std::string_view)> run) {
  if (IsTraced(run)) return;
  std::vector<SharedRecord> records;
  for (std::string_view pair : pairs) {
    ASSERT_OK_AND_ASSIGN(SharedRecord record,
                         Record(pair, ::testing::TempDir()));
    records.push_back(std::move(record));
  }
  ASSERT_OK_AND_ASSIGN(std::string program,
                       syscalls::readlink("/proc/self/exe"));
  ASSERT_OK_AND_ASSIGN(std::vector<NamedRecord> named,
                       NameRecords(records, program));
  ExpectSharedList(named);
}

void PrintSharedMemory(absl::FunctionRef<void(std::string_view)> run) {
  if (IsTraced(run)) return;
  ASSERT_OK_AND_ASSIGN(SharedRecord record, Record(TestArgument(kPrintedPair),
                                                   ::testing::TempDir()));
  absl::PrintF("%s", RenderSharedRecord(record));
}

}  // namespace bedrock
