// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the census reads the real Linux /proc filesystem,
// exercises child processes and gtest listener callbacks, captures live
// address-sanitizer stacks, and compares variable-length string paths in
// absl::btree_map, none of which crux-llvm can model or execute.
#include "bedrock/testonly/fd_census.h"

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/cleanup/cleanup.h"
#include "absl/log/check.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/strip.h"
#include "absl/synchronization/notification.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_environment.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest-spi.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::AllOf;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::Optional;

struct ProbeRun {
  bool ok = false;
  std::string output;
};

std::string ProbePath() { return TestArgument("fd_census_probe"); }

std::string TempDir() {
  std::optional<std::string> dir = syscalls::getenv("TEST_TMPDIR");
  CHECK(dir.has_value()) << "TEST_TMPDIR env var must be set";
  return *dir;
}

std::vector<std::string> ChildEnvWithoutGtestRunnerVars() {
  std::vector<std::string> filtered;
  for (const std::string &entry : CallersEnvironment()) {
    if (absl::StartsWith(entry, "TEST_PREMATURE_EXIT_FILE=") ||
        absl::StartsWith(entry, "XML_OUTPUT_FILE=") ||
        absl::StartsWith(entry, "GTEST_OUTPUT=")) {
      continue;
    }
    filtered.push_back(entry);
  }
  return filtered;
}

ProbeRun RunProbe(std::string_view filter) {
  std::vector<std::string> argv = {
      "fd_census_probe",
      absl::StrCat("--gtest_filter=", filter),
  };
  // Prevent the child gtest run from unlinking or overwriting the parent test's
  // Bazel premature-exit / XML output files.
  std::vector<std::pair<std::string, std::string>> extra_env = {
      {"TEST_PREMATURE_EXIT_FILE", ""},
      {"XML_OUTPUT_FILE", ""},
      {"GTEST_OUTPUT", ""},
  };
  absl::StatusOr<ProgramRun> run = RunProgram(
      ProbePath(), argv, Capture::kOutput, {.environment = extra_env});
  if (!run.ok()) {
    ADD_FAILURE() << "failed to run probe: " << run.status();
    return {};
  }
  return {.ok = run->wait_status == 0, .output = std::move(run->output)};
}

absl::StatusOr<int> FdNumber(const FileDescriptor &fd) {
  std::string proc_path = ProcFdPath(fd);
  std::string_view suffix = proc_path;
  if (!absl::ConsumePrefix(&suffix, "/proc/self/fd/")) {
    return InternalErrorBuilder() << "unexpected ProcFdPath: " << proc_path;
  }
  int num = -1;
  if (!absl::SimpleAtoi(suffix, &num) || num < 0) {
    return InternalErrorBuilder() << "non-numeric ProcFdPath: " << proc_path;
  }
  return num;
}

absl::StatusOr<std::string> WaitForReadyLine(const FileDescriptor &fd) {
  std::string out;
  constexpr size_t kChunkBytes = 256;
  std::array<char, kChunkBytes> buf = {};
  while (!absl::StrContains(out, "READY\n")) {
    ASSIGN_OR_RETURN(size_t n, BackingRead(fd, buf.data(), buf.size()));
    if (n == 0) break;
    out.append(buf.data(), n);
  }
  return out;
}

ABSL_ATTRIBUTE_NOINLINE FileDescriptor OpenForDirectStackTest() {
  absl::StatusOr<FileDescriptor> fd = syscalls::open("/dev/null", O_RDONLY);
  CHECK_OK(fd);
  return std::move(*fd);
}

struct PassingProbeCase {
  std::string_view name;
  std::string_view filter;
};

class FdCensusPassingProbeTest
    : public ::testing::TestWithParam<PassingProbeCase> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(FdCensusPassingProbeTest, Passes) {
  ProbeRun run = RunProbe(GetParam().filter);
  EXPECT_TRUE(run.ok) << run.output;
  EXPECT_THAT(run.output, Not(HasSubstr("fd_census: skipped tests:")));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, FdCensusPassingProbeTest,
    ::testing::Values(
        PassingProbeCase{"CleanTest", "Probe.Clean"},
        PassingProbeCase{"ClosingPreexistingDescriptor",
                         "SuiteWithPreexisting.ClosesPreexistingDescriptor"},
        PassingProbeCase{"SetUpTestSuiteDescriptorLivesAcrossTests",
                         "SuiteKeepsDescriptor.*"}),
    CaseName());

TEST(FdCensusTest, ConcurrentThreadSkipsAndReportsCount) {
  ProbeRun run = RunProbe("ConcurrentSuite.ChurnsDescriptorsDuringCensus");
  EXPECT_TRUE(run.ok) << run.output;
  EXPECT_THAT(
      run.output,
      HasSubstr(
          "fd_census: skipped tests: 1 (live sibling thread), 0 (no /proc)"));
}

struct FailingProbeCase {
  std::string_view name;
  std::string_view filter;
  std::string_view expected_substr;
  std::string_view asan_substr = {};
};

class FdCensusFailingProbeTest
    : public ::testing::TestWithParam<FailingProbeCase> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(FdCensusFailingProbeTest, FailsWithExpectedReport) {
  ProbeRun run = RunProbe(GetParam().filter);
  EXPECT_FALSE(run.ok) << run.output;
  EXPECT_THAT(run.output,
              AllOf(HasSubstr("fd "), HasSubstr(GetParam().expected_substr)));
#if __has_feature(address_sanitizer)
  if (!GetParam().asan_substr.empty()) {
    EXPECT_THAT(run.output, HasSubstr(GetParam().asan_substr));
  }
#endif
}

std::vector<FailingProbeCase> FailingProbeCases() {
  std::vector<FailingProbeCase> cases = {
      {.name = "LeakingTest",
       .filter = "Probe.LeaksDescriptor",
       .expected_substr = "fd_census_leaked_file",
       .asan_substr = "OpenLeakedFileForStackTest"},
      {.name = "ReusingDescriptorNumberForAnotherFile",
       .filter = "SuiteWithPreexisting.ReusesDescriptorNumberForAnotherFile",
       .expected_substr = "fd_census_preexisting_b"},
      {.name = "ReusingDescriptorNumberForSamePathNewInode",
       .filter =
           "SuiteWithPreexisting.ReusesDescriptorNumberForSamePathNewInode",
       .expected_substr = "fd_census_preexisting_a"},
      {.name = "ReusingDescriptorNumberForDifferentAnonInode",
       .filter =
           "SuiteWithAnonInode.ReusesDescriptorNumberForDifferentAnonInode",
       .expected_substr = "eventpoll"},
      {.name = "SetUpTestSuiteLeak",
       .filter = "SuiteLeaksDescriptor.Body",
       .expected_substr = "fd_census_leaked_file"},
  };
// Under the thread sanitizer, the first pthread_create lazily starts a
// permanent background thread, so /proc/self/task keeps a live sibling thread
// after join() and the census intentionally skips.
#if !__has_feature(thread_sanitizer)
  cases.push_back({.name = "JoinedThreadLeak",
                   .filter = "Probe.JoinedThreadLeakIsCaught",
                   .expected_substr = "fd_census_leaked_file"});
#endif
  return cases;
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(Cases, FdCensusFailingProbeTest,
                         ::testing::ValuesIn(FailingProbeCases()), CaseName());

TEST(FdCensusTest, ChildWithExtraDescriptorFails) {
  ASSERT_OK_AND_ASSIGN(std::string dir,
                       MakeTempDirectory(TempDir(), "child_extra_"));
  absl::Cleanup clean = [&] { RemoveAll(dir); };
  std::string out_path = absl::StrCat(dir, "/output.txt");
  std::string extra_path = absl::StrCat(dir, "/inherited_file");
  ASSERT_THAT(WriteStringToFile(extra_path, "x"), IsOk());
  // Descriptor 7 stays open across exec (posix_spawn_file_actions_addopen does
  // not set O_CLOEXEC).
  constexpr int kExtraFd = 7;
  constexpr mode_t kOutputMode = 0600;
  std::vector<syscalls::SpawnAction> actions = {
      syscalls::SpawnAction::Open(STDOUT_FILENO, out_path,
                                  O_WRONLY | O_CREAT | O_APPEND, kOutputMode),
      syscalls::SpawnAction::Open(STDERR_FILENO, out_path,
                                  O_WRONLY | O_CREAT | O_APPEND, kOutputMode),
      syscalls::SpawnAction::Open(kExtraFd, extra_path, O_RDONLY, 0),
  };
  std::vector<std::string> argv = {"fd_census_probe",
                                   "--gtest_filter=Probe.Clean"};
  ASSERT_OK_AND_ASSIGN(pid_t pid,
                       syscalls::posix_spawn(ProbePath(), actions, argv,
                                             ChildEnvWithoutGtestRunnerVars()));
  int wait_status = 0;
  ASSERT_THAT(syscalls::waitpid(pid, &wait_status, 0).status(), IsOk());
  ASSERT_OK_AND_ASSIGN(std::string output, ReadFileToString(out_path));
  EXPECT_NE(wait_status, 0) << output;
  EXPECT_THAT(output, AllOf(HasSubstr("fd 7"), HasSubstr("inherited_file")));
}

void ExpectCleanExecChildHasNoExtraFds() {
  ASSERT_OK_AND_ASSIGN(auto clean_ready,
                       syscalls::socketpair(AF_UNIX, SOCK_STREAM, 0));
  ASSERT_OK_AND_ASSIGN(auto clean_hold,
                       syscalls::socketpair(AF_UNIX, SOCK_STREAM, 0));
  ASSERT_OK_AND_ASSIGN(int hold_read_fd, FdNumber(clean_hold.first));
  ASSERT_OK_AND_ASSIGN(int ready_write_fd, FdNumber(clean_ready.second));
  std::vector<syscalls::SpawnAction> clean_actions = {
      syscalls::SpawnAction::Dup2(hold_read_fd, STDIN_FILENO),
      syscalls::SpawnAction::Dup2(ready_write_fd, STDOUT_FILENO),
      syscalls::SpawnAction::Open(STDERR_FILENO, "/dev/null", O_WRONLY, 0),
  };
  std::vector<std::string> clean_argv = {
      "fd_census_probe", "--gtest_filter=Probe.WaitForStdinEof"};
  ASSERT_OK_AND_ASSIGN(
      pid_t clean_child,
      syscalls::posix_spawn(ProbePath(), clean_actions, clean_argv,
                            ChildEnvWithoutGtestRunnerVars()));
  absl::Cleanup reap_clean = [&] {
    LogIfFailed(clean_hold.second.Close(), "closing clean child hold pipe");
    LogIfFailed(syscalls::waitpid(clean_child, nullptr, 0).status(),
                "reaping clean child process");
  };
  ASSERT_THAT(clean_ready.second.Close(), IsOk());
  ASSERT_THAT(clean_hold.first.Close(), IsOk());
  ASSERT_OK_AND_ASSIGN(std::string ready_out,
                       WaitForReadyLine(clean_ready.first));
  ASSERT_THAT(ready_out, HasSubstr("READY\n"));
  EXPECT_THAT(CheckChildDescriptors(clean_child), IsOkAndHolds(IsEmpty()));
  ASSERT_THAT(clean_hold.second.Close(), IsOk());
  int clean_status = 0;
  ASSERT_THAT(syscalls::waitpid(clean_child, &clean_status, 0).status(),
              IsOk());
  std::move(reap_clean).Cancel();
  EXPECT_EQ(clean_status, 0) << ready_out;
}

void ExpectForkedChildWithExtraFdIsDetected() {
  ASSERT_OK_AND_ASSIGN(std::string dir,
                       MakeTempDirectory(TempDir(), "child_pid_"));
  absl::Cleanup clean = [&] { RemoveAll(dir); };
  std::string extra_path = absl::StrCat(dir, "/leaked_to_child");
  ASSERT_THAT(WriteStringToFile(extra_path, "x"), IsOk());
  ASSERT_OK_AND_ASSIGN(auto ready_pipe,
                       syscalls::socketpair(AF_UNIX, SOCK_STREAM, 0));
  ASSERT_OK_AND_ASSIGN(auto hold_pipe,
                       syscalls::socketpair(AF_UNIX, SOCK_STREAM, 0));
  ASSERT_OK_AND_ASSIGN(pid_t child, syscalls::fork());
  if (child == 0) {
    // Open an extra descriptor in the child (higher than 2) and signal parent.
    absl::StatusOr<FileDescriptor> extra =
        BackingOpenat(DirFd::kCwd, extra_path, O_RDONLY);
    CHECK_OK(extra);
    std::move(*extra).Leak();
    CHECK_OK(ready_pipe.first.Close());
    CHECK_OK(hold_pipe.second.Close());
    char b = '1';
    CHECK_OK(BackingWrite(ready_pipe.second, &b, 1).status());
    CHECK_OK(ready_pipe.second.Close());
    absl::StatusOr<size_t> done = BackingRead(hold_pipe.first, &b, 1);
    LogIfFailed(done.status(), "child waiting for parent close");
    syscalls::_exit(done.ok() ? 0 : 1);
  }
  absl::Cleanup reap = [&] {
    LogIfFailed(hold_pipe.second.Close(), "closing child hold pipe");
    LogIfFailed(syscalls::waitpid(child, nullptr, 0).status(),
                "reaping child process");
  };
  ASSERT_THAT(ready_pipe.second.Close(), IsOk());
  ASSERT_THAT(hold_pipe.first.Close(), IsOk());
  char b = 0;
  ASSERT_OK_AND_ASSIGN(size_t got, BackingRead(ready_pipe.first, &b, 1));
  ASSERT_EQ(got, 1U);
  ASSERT_OK_AND_ASSIGN(std::vector<FdEntry> extras,
                       CheckChildDescriptors(child));
  bool saw_leaked = false;
  for (const FdEntry &entry : extras) {
    if (absl::StrContains(entry.target, "leaked_to_child")) saw_leaked = true;
  }
  EXPECT_TRUE(saw_leaked);
}

TEST(FdCensusTest, CheckChildDescriptorsDetectsExtraFdAndPassesCleanChild) {
  ExpectCleanExecChildHasNoExtraFds();
  ExpectForkedChildWithExtraFdIsDetected();
}

TEST(FdCensusTest, SnapshotErrorProducesFailure) {
  ASSERT_OK_AND_ASSIGN(std::string bad_proc,
                       MakeTempDirectory(TempDir(), "bad_proc_"));
  absl::Cleanup clean = [&] { RemoveAll(bad_proc); };
  std::string self_dir = absl::StrCat(bad_proc, "/self");
  constexpr mode_t kDirMode = 0700;
  ASSERT_THAT(BackingMkdirat(DirFd::kCwd, self_dir, kDirMode), IsOk());
  ASSERT_THAT(WriteStringToFile(absl::StrCat(self_dir, "/stat"), "broken"),
              IsOk());

  const ::testing::UnitTest *unit_test = ::testing::UnitTest::GetInstance();
  const ::testing::TestInfo *info = unit_test->current_test_info();
  ASSERT_NE(info, nullptr);

  // Unparseable /proc/self/stat must fail loudly rather than skipping.
  FdCensusListener stat_listener({.proc_root = bad_proc});
  EXPECT_NONFATAL_FAILURE(stat_listener.OnTestStart(*info),
                          "not a /proc stat file");
  ::testing::internal::CaptureStderr();
  stat_listener.OnTestEnd(*info);
  stat_listener.OnTestProgramEnd(*unit_test);
  EXPECT_THAT(::testing::internal::GetCapturedStderr(), IsEmpty());

  // Valid single-threaded stat with missing /proc/self/fd counts as no /proc.
  std::string valid_stat =
      "1 (test) S 0 0 0 0 0 0 0 0 0 0 0 0 0 0 20 0 1 0 0 0 0\n";
  ASSERT_THAT(WriteStringToFile(absl::StrCat(self_dir, "/stat"), valid_stat),
              IsOk());
  FdCensusListener missing_fd_listener({.proc_root = bad_proc});
  ::testing::internal::CaptureStderr();
  missing_fd_listener.OnTestStart(*info);
  missing_fd_listener.OnTestEnd(*info);
  missing_fd_listener.OnTestProgramEnd(*unit_test);
  EXPECT_THAT(
      ::testing::internal::GetCapturedStderr(),
      HasSubstr(
          "fd_census: skipped tests: 0 (live sibling thread), 1 (no /proc)"));

  // Valid single-threaded stat, but a non-symlink entry under /proc/self/fd
  // makes readlinkat return EINVAL, which must fail loudly.
  std::string fd_dir = absl::StrCat(self_dir, "/fd");
  ASSERT_THAT(BackingMkdirat(DirFd::kCwd, fd_dir, kDirMode), IsOk());
  ASSERT_THAT(WriteStringToFile(absl::StrCat(fd_dir, "/5"), "not a symlink"),
              IsOk());
  FdCensusListener fd_listener({.proc_root = bad_proc});
  EXPECT_NONFATAL_FAILURE(fd_listener.OnTestStart(*info), "readlinkat");
}

TEST(FdCensusTest, LiveThreadAtTestEndSkipsAndReportsCount) {
  const ::testing::UnitTest *unit_test = ::testing::UnitTest::GetInstance();
  const ::testing::TestInfo *info = unit_test->current_test_info();
  ASSERT_NE(info, nullptr);

  FdCensusListener listener;
  listener.OnTestStart(*info);
  absl::Notification started;
  absl::Notification release;
  std::thread worker([&] {
    started.Notify();
    release.WaitForNotification();
  });
  started.WaitForNotification();
  ::testing::internal::CaptureStderr();
  listener.OnTestEnd(*info);
  listener.OnTestProgramEnd(*unit_test);
  std::string err = ::testing::internal::GetCapturedStderr();
  release.Notify();
  worker.join();
  EXPECT_THAT(
      err,
      HasSubstr(
          "fd_census: skipped tests: 1 (live sibling thread), 0 (no /proc)"));
}

TEST(FdCensusTest, ProgramWithoutProcSkipsAndReportsCount) {
  ASSERT_OK_AND_ASSIGN(std::string empty_proc,
                       MakeTempDirectory(TempDir(), "no_proc_"));
  absl::Cleanup clean = [&] { RemoveAll(empty_proc); };
  EXPECT_THAT(HasLiveOtherThread(empty_proc), IsOkAndHolds(std::nullopt));
  EXPECT_THAT(TakeSelfFdSnapshot(empty_proc), IsOkAndHolds(std::nullopt));
  EXPECT_THAT(CheckSelfChildDescriptors(empty_proc), IsOkAndHolds(IsEmpty()));

  const ::testing::UnitTest *unit_test = ::testing::UnitTest::GetInstance();
  const ::testing::TestSuite *suite = unit_test->current_test_suite();
  const ::testing::TestInfo *info = unit_test->current_test_info();
  ASSERT_NE(suite, nullptr);
  ASSERT_NE(info, nullptr);

  FdCensusListener listener({.proc_root = empty_proc});
  ::testing::internal::CaptureStderr();
  listener.OnTestProgramStart(*unit_test);
  listener.OnTestSuiteStart(*suite);
  listener.OnTestStart(*info);
  // Leaving a descriptor open across OnTestEnd does not crash or fail when
  // /proc is absent; close it before returning so this test stays clean.
  {
    ASSERT_OK_AND_ASSIGN(FileDescriptor fd,
                         syscalls::open("/dev/null", O_RDONLY));
    listener.OnTestEnd(*info);
    ASSERT_THAT(fd.Close(), IsOk());
  }
  listener.OnTestSuiteEnd(*suite);
  listener.OnTestProgramEnd(*unit_test);
  std::string err = ::testing::internal::GetCapturedStderr();
  EXPECT_THAT(
      err,
      HasSubstr(
          "fd_census: skipped tests: 0 (live sibling thread), 1 (no /proc)"));
}

TEST(FdCensusTest, TakeSelfFdSnapshotExcludesOwnScanDescriptor) {
  ASSERT_OK_AND_ASSIGN(std::string dir,
                       MakeTempDirectory(TempDir(), "self_snap_"));
  absl::Cleanup clean = [&] { RemoveAll(dir); };
  std::string path = absl::StrCat(dir, "/marker_file");
  constexpr mode_t kMarkerMode = 0600;
  ASSERT_OK_AND_ASSIGN(FileDescriptor fd,
                       BackingOpenat(DirFd::kCwd, path,
                                     O_CREAT | O_RDWR | O_TRUNC, kMarkerMode));
  ASSERT_OK_AND_ASSIGN(struct stat st, BackingFstat(fd));
  ASSERT_OK_AND_ASSIGN(std::optional<FdSnapshot> snap, TakeSelfFdSnapshot());
  if (!snap.has_value()) {
    ADD_FAILURE() << "procfs unexpectedly unavailable";
    return;
  }
  bool saw_marker = false;
  for (const auto &[num, entry] : *snap) {
    EXPECT_NE(entry.target, "/proc/self/fd") << "scan fd leaked into snapshot";
    EXPECT_FALSE(absl::EndsWith(entry.target, "/fd"))
        << "unexpected /proc/*/fd entry: " << entry.target;
    if (entry.target == path) {
      saw_marker = true;
      EXPECT_TRUE(entry.has_stat);
      EXPECT_EQ(entry.dev, st.st_dev);
      EXPECT_EQ(entry.ino, st.st_ino);
    }
  }
  EXPECT_TRUE(saw_marker);
}

TEST(FdCensusTest, KnownRuntimeDescriptorsAreExempt) {
  RuntimeDescriptorContext ctx = {
      .llvm_profile_file = "/tmp/coverage/run_%p.profraw",
      .sanitizer_log_prefixes = {"/tmp/asan_log"},
  };
  // Arbitrary descriptor numbers above stdin/stdout/stderr for unit testing.
  constexpr int kFdProfraw = 5;
  constexpr int kFdDeletedProfraw = 6;
  constexpr int kFdAsanLog = 7;
  constexpr int kFdNormal = 8;
  constexpr int kFdDevNull = 9;
  FdEntry profraw = {.fd = kFdProfraw,
                     .target = "/tmp/coverage/run_123.profraw"};
  FdEntry deleted_profraw = {.fd = kFdDeletedProfraw,
                             .target = "/tmp/other.profraw (deleted)"};
  FdEntry asan_log = {.fd = kFdAsanLog, .target = "/tmp/asan_log.12345"};
  FdEntry normal = {.fd = kFdNormal, .target = "/tmp/some_file"};
  FdEntry dev_null = {.fd = kFdDevNull, .target = "/dev/null"};

  EXPECT_TRUE(IsKnownRuntimeDescriptor(profraw, ctx));
  EXPECT_TRUE(IsKnownRuntimeDescriptor(deleted_profraw, ctx));
  EXPECT_TRUE(IsKnownRuntimeDescriptor(asan_log, ctx));
  EXPECT_FALSE(IsKnownRuntimeDescriptor(normal, ctx));
  EXPECT_FALSE(IsKnownRuntimeDescriptor(dev_null, ctx));
}

TEST(FdCensusTest, OpenStackRecordedUnderAsanOnly) {
  FileDescriptor fd = OpenForDirectStackTest();
  ASSERT_OK_AND_ASSIGN(int num, FdNumber(fd));
  {
    BorrowedFd borrowed(num);
    EXPECT_TRUE(borrowed.get().valid());
  }
  std::string stack = FormatDescriptorOpenStack(num);
#if __has_feature(address_sanitizer)
  EXPECT_THAT(stack, HasSubstr("OpenForDirectStackTest"));
#else
  EXPECT_THAT(stack, IsEmpty());
#endif
  ASSERT_THAT(fd.Close(), IsOk());
  EXPECT_THAT(FormatDescriptorOpenStack(num), IsEmpty());
}

struct HeldChild {
  pid_t pid = -1;
  FileDescriptor hold_write;

  absl::Status Reap() {
    RETURN_IF_ERROR(hold_write.Close());
    int status = 0;
    RETURN_IF_ERROR(syscalls::waitpid(pid, &status, 0).status());
    pid = -1;
    return absl::OkStatus();
  }
};

// Spawns a child that blocks on a socketpair until Reap() closes the parent's
// end and waitpid() synchronously runs release_task() -> __unhash_process() ->
// detach_pid(PIDTYPE_PID) (kernel/exit.c:wait_task_zombie, Linux v7.3-rc7).
absl::StatusOr<HeldChild> SpawnHeldChild() {
  ASSIGN_OR_RETURN(auto hold, syscalls::socketpair(AF_UNIX, SOCK_STREAM, 0));
  ASSIGN_OR_RETURN(pid_t child, syscalls::fork());
  if (child == 0) {
    CHECK_OK(hold.second.Close());
    char b = 0;
    absl::StatusOr<size_t> done = BackingRead(hold.first, &b, 1);
    LogIfFailed(done.status(), "held child waiting for parent close");
    syscalls::_exit(done.ok() ? 0 : 1);
  }
  RETURN_IF_ERROR(hold.first.Close());
  return HeldChild{.pid = child, .hold_write = std::move(hold.second)};
}

TEST(FdCensusTest, ReapedTaskStatReturnsNotLiveAndRealErrorsFail) {
  ASSERT_OK_AND_ASSIGN(HeldChild child, SpawnHeldChild());
  absl::Cleanup reap = [&] {
    if (child.pid > 0) LogIfFailed(child.Reap(), "reaping held child");
  };
  // /proc/<child>/task/<child>/stat uses proc_tid_stat via
  // proc_single_file_operations -> proc_single_show (fs/proc/base.c, Linux
  // v7.3-rc7), the same inode and file ops as /proc/self/task/<tid>/stat.
  ASSERT_OK_AND_ASSIGN(
      FileDescriptor stat_fd,
      syscalls::open(
          absl::StrCat("/proc/", child.pid, "/task/", child.pid, "/stat"),
          O_RDONLY));
  EXPECT_THAT(IsTaskStatLive(stat_fd), IsOkAndHolds(true));
  ASSERT_THAT(child.Reap(), IsOk());
  EXPECT_THAT(IsTaskStatLive(stat_fd), IsOkAndHolds(false));

  // Real read errors (EISDIR on a directory fd) and malformed stat files must
  // still fail loudly.
  ASSERT_OK_AND_ASSIGN(
      FileDescriptor dir_fd,
      syscalls::open("/proc/self/task", O_RDONLY | O_DIRECTORY));
  absl::StatusOr<bool> dir_res = IsTaskStatLive(dir_fd);
  EXPECT_FALSE(dir_res.ok());
  EXPECT_EQ(StatusToErrno(dir_res.status()), EISDIR);

  ASSERT_OK_AND_ASSIGN(std::string dir,
                       MakeTempDirectory(TempDir(), "bad_stat_"));
  absl::Cleanup clean = [&] { RemoveAll(dir); };
  std::string bad_stat = absl::StrCat(dir, "/stat");
  ASSERT_THAT(WriteStringToFile(bad_stat, "broken"), IsOk());
  ASSERT_OK_AND_ASSIGN(FileDescriptor bad_fd,
                       syscalls::open(bad_stat, O_RDONLY));
  EXPECT_THAT(IsTaskStatLive(bad_fd), Not(IsOk()));
}

TEST(FdCensusTest, ReapedProcessFdDirReturnsNulloptAndRealErrorsFail) {
  ASSERT_OK_AND_ASSIGN(HeldChild child, SpawnHeldChild());
  absl::Cleanup reap = [&] {
    if (child.pid > 0) LogIfFailed(child.Reap(), "reaping held child");
  };
  ASSERT_OK_AND_ASSIGN(FileDescriptor pid_dir,
                       syscalls::open(absl::StrCat("/proc/", child.pid),
                                      O_RDONLY | O_DIRECTORY));
  ASSERT_OK_AND_ASSIGN(FileDescriptor fd_dir,
                       syscalls::open(absl::StrCat("/proc/", child.pid, "/fd"),
                                      O_RDONLY | O_DIRECTORY));
  EXPECT_THAT(TakeProcessFdSnapshotAt(pid_dir, "fd"),
              IsOkAndHolds(Optional(Not(IsEmpty()))));
  ASSERT_THAT(child.Reap(), IsOk());

  // After waitpid() releases the child:
  // - openat(pid_dir, "fd") hits proc_pid_permission (fs/proc/base.c, Linux
  //   v7.3-rc7) -> ESRCH;
  // - getdents64(fd_dir) hits proc_readfd_common (fs/proc/fd.c, Linux
  //   v7.3-rc7) -> ENOENT.
  EXPECT_THAT(TakeProcessFdSnapshotAt(pid_dir, "fd"),
              IsOkAndHolds(std::nullopt));
  EXPECT_THAT(TakeFdSnapshotFromDir(fd_dir), IsOkAndHolds(std::nullopt));

  // Real errors on openat (ELOOP) and getdents64 (ENOTDIR) must still fail.
  ASSERT_OK_AND_ASSIGN(std::string dir,
                       MakeTempDirectory(TempDir(), "fd_dir_err_"));
  absl::Cleanup clean = [&] { RemoveAll(dir); };
  std::string loop_path = absl::StrCat(dir, "/loop");
  ASSERT_THAT(syscalls::symlink(loop_path, loop_path), IsOk());
  absl::StatusOr<std::optional<FdSnapshot>> loop_res =
      TakeProcessFdSnapshotAt(DirFd::kCwd, loop_path);
  EXPECT_FALSE(loop_res.ok());
  EXPECT_EQ(StatusToErrno(loop_res.status()), ELOOP);

  ASSERT_OK_AND_ASSIGN(FileDescriptor dev_null,
                       syscalls::open("/dev/null", O_RDONLY));
  absl::StatusOr<std::optional<FdSnapshot>> non_dir_res =
      TakeFdSnapshotFromDir(dev_null);
  EXPECT_FALSE(non_dir_res.ok());
  EXPECT_EQ(StatusToErrno(non_dir_res.status()), ENOTDIR);
}

TEST(FdCensusTest, SiblingTaskVanishedBeforeOpenIsNotLiveAndRealErrorsFail) {
  ASSERT_OK_AND_ASSIGN(std::string fake_proc,
                       MakeTempDirectory(TempDir(), "vanished_task_"));
  absl::Cleanup clean = [&] { RemoveAll(fake_proc); };
  constexpr mode_t kDirMode = 0700;
  std::string self_dir = absl::StrCat(fake_proc, "/self");
  std::string task_dir = absl::StrCat(self_dir, "/task");
  ASSERT_THAT(BackingMkdirat(DirFd::kCwd, self_dir, kDirMode), IsOk());
  ASSERT_THAT(BackingMkdirat(DirFd::kCwd, task_dir, kDirMode), IsOk());
  // Field 20 (num_threads) is 2 so HasLiveOtherThread scans /self/task.
  std::string two_threads_stat =
      "1 (test) S 0 0 0 0 0 0 0 0 0 0 0 0 0 0 20 0 2 0 0 0 0\n";
  ASSERT_THAT(
      WriteStringToFile(absl::StrCat(self_dir, "/stat"), two_threads_stat),
      IsOk());

  // Sibling task directory without stat -> ENOENT on open -> treated as gone.
  pid_t sibling_tid = syscalls::gettid() + 1;
  std::string sibling_entry = absl::StrCat(task_dir, "/", sibling_tid);
  ASSERT_THAT(BackingMkdirat(DirFd::kCwd, sibling_entry, kDirMode), IsOk());
  EXPECT_THAT(HasLiveOtherThread(fake_proc), IsOkAndHolds(false));

  // Non-ENOENT error on open (ENOTDIR when the tid entry is a regular file)
  // must still fail loudly.
  ASSERT_THAT(syscalls::rmdir(sibling_entry), IsOk());
  ASSERT_THAT(WriteStringToFile(sibling_entry, "not a directory"), IsOk());
  absl::StatusOr<std::optional<bool>> err_res = HasLiveOtherThread(fake_proc);
  EXPECT_FALSE(err_res.ok());
  EXPECT_EQ(StatusToErrno(err_res.status()), ENOTDIR);
}

}  // namespace
}  // namespace bedrock
