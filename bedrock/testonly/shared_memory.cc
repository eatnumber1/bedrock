// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/shared_memory.h"

// include-cleaner looks for WIFEXITED in <stdlib.h>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros' header
#include <stdlib.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/functional/any_invocable.h"
#include "absl/functional/function_ref.h"
#include "absl/log/check.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/synchronization/notification.h"
#include "bedrock/environment.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/debug_types.h"
#include "bedrock/testonly/instruction_pins.h"
#include "bedrock/testonly/shared_places.h"
#include "bedrock/testonly/shared_trace.h"
#include "bedrock/testonly/synthetic_cpu.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/testonly/trace_accesses.h"
#include "bedrock/thread.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "valgrind.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;

// The arguments that tell the program which pair is compared in it, and which
// thread is the first. Not set in the test that valgrind did not start.
constexpr std::string_view kPair = "shared_memory_pair";
constexpr std::string_view kFirstThread = "shared_memory_first_thread";
// Those that shared_memory_test.bzl sets: the files' paths.
constexpr std::string_view kList = "shared_list";
constexpr std::string_view kValgrind = "valgrind";
constexpr std::string_view kLackey = "lackey";
constexpr std::string_view kDwarfdump = "dwarfdump";
constexpr std::string_view kSymbolizer = "symbolizer";

constexpr int kThreads = 2;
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

// What is shared, with where it is used.
using Uses = absl::btree_map<std::string, std::string>;

class Comparison {
 public:
  explicit Comparison(std::string directory)
      : directory_(std::move(directory)) {}

  // Has valgrind run this test for `pair`, once with each thread first.
  absl::Status Compare(std::string_view pair) {
    Compared &compared = compared_[std::string(pair)];
    for (int first_thread = 0; first_thread < kThreads; ++first_thread) {
      ASSIGN_OR_RETURN(SharedBytes shared, Run(pair, first_thread));
      compared.at(static_cast<size_t>(first_thread)) = std::move(shared);
    }
    return absl::OkStatus();
  }

  // Of all that were compared. The other programs read all debug information
  // each time, so they are asked once.
  absl::StatusOr<Uses> Rows() const {
    ASSIGN_OR_RETURN(std::string program, syscalls::readlink("/proc/self/exe"));
    AskedAddresses asked;
    for (const auto &[pair, compared] : compared_) {
      for (const SharedBytes &shared : compared) AddAddresses(shared, asked);
    }
    ASSIGN_OR_RETURN(std::string code, Symbols(program, "", asked.code));
    ASSIGN_OR_RETURN(std::string data, Symbols(program, "DATA ", asked.data));
    ASSIGN_OR_RETURN(auto variables, ParseVariables(data));
    ASSIGN_OR_RETURN(std::string dump, Output({TestArgument(kDwarfdump),
                                               "--debug-info", program}));
    SourcePlaces places = ParseSourcePlaces(code);
    DebugTypes types(dump);
    Uses rows;
    for (const auto &[pair, compared] : compared_) {
      ASSIGN_OR_RETURN(Uses first_before,
                       PlacesOf(compared[0], places, variables, types),
                       _ << pair);
      ASSIGN_OR_RETURN(Uses second_before,
                       PlacesOf(compared[1], places, variables, types),
                       _ << pair);
      rows.merge(RowsOf(pair, first_before, second_before));
    }
    return rows;
  }

 private:
  // By the thread that is first.
  using Compared = std::array<SharedBytes, kThreads>;

  // What the program that `argv` names prints.
  static absl::StatusOr<std::string> Output(
      const std::vector<std::string> &argv) {
    ASSIGN_OR_RETURN(ProgramRun run,
                     RunProgram(argv.front(), argv, Capture::kStdout));
    if (!WIFEXITED(run.wait_status) || WEXITSTATUS(run.wait_status) != 0) {
      return InternalErrorBuilder() << argv.front() << " failed";
    }
    return std::move(run.output);
  }

  static absl::StatusOr<std::string> Symbols(
      std::string_view program, std::string_view prefix,
      const absl::btree_set<uint64_t> &addresses) {
    std::vector<std::string> argv = {TestArgument(kSymbolizer), "--addresses",
                                     absl::StrCat("--obj=", program)};
    // Without one it reads them from its input.
    if (addresses.empty()) return "";
    for (uint64_t address : addresses) {
      argv.push_back(absl::StrCat(prefix, "0x", absl::Hex(address)));
    }
    return Output(argv);
  }

  absl::StatusOr<SharedBytes> Run(std::string_view pair,
                                  int first_thread) const {
    std::string directory =
        absl::StrCat(directory_, "/", pair, ".", first_thread);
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
        absl::StrCat("--gtest_filter=", test.test_suite_name(), ".",
                     test.name()),
        absl::StrCat("--", kPair, "=", pair),
        absl::StrCat("--", kFirstThread, "=", first_thread)};
    std::vector<std::pair<std::string, std::string>> variables = {
        {"VALGRIND_LIB", lackey.substr(0, lackey.rfind('/'))},
        {"TEST_TMPDIR", directory}};
    ASSIGN_OR_RETURN(
        ProgramRun run,
        RunProgram(valgrind, argv, Capture::kOutput,
                   {.environment = variables, .replace_environment = true}));
    if (!WIFEXITED(run.wait_status) || WEXITSTATUS(run.wait_status) != 0) {
      return InternalErrorBuilder() << pair << ": " << run.output;
    }
    ASSIGN_OR_RETURN(std::string text, ReadFileToString(log));
    SharedTrace trace;
    for (std::string_view line : absl::StrSplit(text, '\n')) trace.Read(line);
    return std::move(trace).Shared();
  }

  std::string directory_;
  absl::btree_map<std::string, Compared> compared_;
};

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
  if (std::optional<std::string> pair = FindTestArgument(kPair);
      pair.has_value()) {
    ASSERT_EQ(SyntheticCpu(), kValgrindCpu)
        << "the list is that of another CPU: has this host no AVX2?";
    run(*pair);
    return;
  }
  absl::flat_hash_map<std::string, std::string> environment = ReadEnvironment();
  std::string path = TestArgument(kList);
  ASSERT_OK_AND_ASSIGN(std::string text, ReadFileToString(path));
  Comparison comparison(environment.at("TEST_TMPDIR"));
  for (std::string_view pair : pairs) {
    ASSERT_THAT(comparison.Compare(pair), IsOk());
  }
  ASSERT_OK_AND_ASSIGN(Uses rows, comparison.Rows());
  std::vector<std::string> failures =
      CompareSharedList(ParseSharedList(text), rows);
  if (failures.empty()) return;
  const std::string &outputs = environment.at("TEST_UNDECLARED_OUTPUTS_DIR");
  EXPECT_THAT(WriteStringToFile(absl::StrCat(outputs, "/", NameOf(path)),
                                RenderSharedList(rows)),
              IsOk());
  ADD_FAILURE() << absl::StrJoin(failures, "\n") << "\n"
                << HowToCopy(outputs, path);
}

}  // namespace bedrock
