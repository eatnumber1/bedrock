// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What guest/init waits on and reports, with the order of the events the
// test's to choose: dump_profraw, finish, mem_report and the wait for the root
// partition's node are cut out of guest/init and run by busybox sh, as in the
// guest, under fakes (fake_tools.cc). Each event is released only after the
// code says it is waiting for it, so a wait that gives up after a count of
// sleeps (sleep is a no-op here), or that does not wait, goes on before the
// event and fails. Environment, from BUILD.bazel: BUSYBOX, FAKE_TOOLS,
// FLIGHT_RECORDER, INIT, TESTUTIL.
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/busybox_shell.h"
#include "test/qemu/environment.h"
#include "test/qemu/environment_of_this_process.h"
#include "test/qemu/test_environment_value.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::EndsWith;

// The mode of the file a spawned process writes its output to.
constexpr mode_t kOutputMode = 0644;

// The part of guest/init from `from` up to `to`.
std::string Init(std::string_view from, std::string_view to) {
  absl::StatusOr<std::string> init =
      ReadFileToString(TestEnvironmentValue("INIT"));
  if (!init.ok()) {
    ADD_FAILURE() << "guest/init: " << init.status();
    return "";
  }
  size_t begin = init->find(from);
  EXPECT_NE(begin, std::string::npos) << from;
  size_t end = init->find(to, begin);
  EXPECT_NE(end, std::string::npos) << to;
  if (begin == std::string::npos || end == std::string::npos) return "";
  return init->substr(begin, end - begin);
}

// guest/init's function `name`.
std::string InitFunction(std::string_view name) {
  return absl::StrCat(Init(absl::StrCat("\n", name, "() {\n"), "\n}\n"),
                      "\n}\n");
}

// The exit status of the child `pid`, once it has exited.
absl::StatusOr<int> Reap(pid_t pid) {
  int status = 0;
  absl::StatusOr<pid_t> reaped = syscalls::waitpid(pid, &status, 0);
  if (!reaped.ok()) return reaped.status();
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

class InitWaitsTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(
        BusyboxShell shell,
        BusyboxShell::Create({"cat", "grep", "head", "ls", "sed"}));
    shell_ = std::make_unique<BusyboxShell>(std::move(shell));
    ASSERT_OK_AND_ASSIGN(testutil_,
                         syscalls::realpath(TestEnvironmentValue("TESTUTIL")));
    ASSERT_OK_AND_ASSIGN(
        std::string flight_recorder,
        syscalls::realpath(TestEnvironmentValue("FLIGHT_RECORDER")));
    ASSERT_OK_AND_ASSIGN(
        std::string fakes,
        syscalls::realpath(TestEnvironmentValue("FAKE_TOOLS")));
    // Functions of the shell too: busybox sh runs its own applet of a name
    // before a program on the PATH, and its killall and reboot are real.
    for (std::string_view name : {"sleep", "sync", "flight_recorder", "reboot",
                                  "killall", "pidof", "tar", "testutil"}) {
      std::string link = Path(absl::StrCat("bin/", name));
      ASSERT_THAT(syscalls::symlink(fakes, link), IsOk());
      absl::StrAppend(&functions_, name, "() { ", link, " \"$@\"; }\n");
    }
    ASSERT_OK_AND_ASSIGN(Environment environment, EnvironmentOfThisProcess());
    environment_ = std::make_unique<Environment>(
        environment.With("PATH", Path("bin"))
            .With("WORK", shell_->work())
            .With("TESTUTIL", testutil_)
            .With("FLIGHT_RECORDER", flight_recorder));
  }

  std::string Path(std::string_view name) const { return shell_->Path(name); }

  // Starts `argv` (argv[0] is the program's path), its output in the file
  // `output`: its pid.
  absl::StatusOr<pid_t> Start(const std::vector<std::string> &argv,
                              const std::string &output) const {
    std::vector<std::string> environment;
    for (const auto &[name, value] : environment_->Entries()) {
      environment.push_back(absl::StrCat(name, "=", value));
    }
    std::vector<syscalls::SpawnAction> actions = {
        syscalls::SpawnAction::Open(STDOUT_FILENO, output,
                                    O_WRONLY | O_CREAT | O_TRUNC, kOutputMode),
        syscalls::SpawnAction::Dup2(STDOUT_FILENO, STDERR_FILENO)};
    return syscalls::posix_spawn(argv[0], actions, argv, environment);
  }

  // Starts `script`, with the fakes, in the guest's shell, its output in `out`.
  absl::StatusOr<pid_t> StartScript(std::string_view script) const {
    return Start(
        {Path("bin/busybox"), "sh", "-c", absl::StrCat(functions_, script)},
        Path("out"));
  }

  // Waits, on the real testutil, until the code under test has started its
  // wait `command`: 0, or another status if `pid` exits first.
  absl::StatusOr<int> WaitsIn(std::string_view command, pid_t pid) const {
    absl::StatusOr<pid_t> waiter =
        Start({testutil_, "waitline", Path("waiting.log"),
               absl::StrCat("waiting ", command), absl::StrCat(pid)},
              Path("waiter.out"));
    if (!waiter.ok()) return waiter.status();
    return Reap(*waiter);
  }

  // Set by SetUp, before any test body runs.
  absl_nullable std::unique_ptr<BusyboxShell> shell_;
  absl_nullable std::unique_ptr<Environment> environment_;
  std::string testutil_;
  std::string functions_;  // the fakes, for the start of a script
};

TEST_F(InitWaitsTest, DumpProfrawWaitsForTheInstrumentedProcessToExit) {
  // The instrumented process writes its profile when the test says, and exits.
  ASSERT_OK_AND_ASSIGN(
      pid_t process,
      Start({Path("bin/busybox"), "sh", "-c",
             R"("$TESTUTIL" waitpath "$WORK/stop"; echo x >"$WORK/profile")"},
            Path("process.out")));
  ASSERT_THAT(shell_->WriteFile("pid", absl::StrCat(process, "\n")), IsOk());
  ASSERT_OK_AND_ASSIGN(
      pid_t shell,
      StartScript(absl::StrCat("COV=$WORK/cov.tar PROGRAM_NAMES=daemon\n",
                               InitFunction("dump_profraw"), "dump_profraw")));
  EXPECT_THAT(WaitsIn("waitexit", shell), IsOkAndHolds(0))
      << "dump_profraw finished with an instrumented process still running";
  ASSERT_THAT(shell_->WriteFile("stop", ""), IsOk());
  EXPECT_THAT(Reap(process), IsOkAndHolds(0));
  EXPECT_THAT(Reap(shell), IsOkAndHolds(0));
  EXPECT_THAT(ReadFileToString(Path("cov.tar")), IsOkAndHolds("complete\n"))
      << "dump_profraw read /cov before the process wrote its profile";
  EXPECT_THAT(ReadFileToString(Path("calls.log")),
              IsOkAndHolds("killall -TERM\n"));
}

TEST_F(InitWaitsTest, InitWaitsForTheRootPartitionNode) {
  ASSERT_OK_AND_ASSIGN(
      pid_t shell,
      StartScript(absl::StrCat(
          "SYSTEMD_ROOT=$WORK/vda1\n",
          Init("  # The kernel finds the disk's partitions",
               "  if ! mount -t ext4"),
          R"(if [ -e "$SYSTEMD_ROOT" ]; then echo x >"$WORK/seen"; fi)")));
  EXPECT_THAT(WaitsIn("waitpath", shell), IsOkAndHolds(0))
      << "init went on to mount the root partition before its node existed";
  ASSERT_THAT(shell_->WriteFile("vda1", ""), IsOk());
  EXPECT_THAT(Reap(shell), IsOkAndHolds(0));
  EXPECT_THAT(ReadFileToString(Path("seen")), IsOkAndHolds("x\n"));
}

TEST_F(InitWaitsTest,
       FinishDrainsTheConsoleBetweenTheRecorderStopAndTheReboot) {
  ASSERT_OK_AND_ASSIGN(
      pid_t shell, StartScript(absl::StrCat(InitFunction("finish"), "finish")));
  EXPECT_THAT(Reap(shell), IsOkAndHolds(0));
  EXPECT_THAT(
      ReadFileToString(Path("calls.log")),
      IsOkAndHolds("flight_recorder stop\nflight_recorder drain\nreboot -f\n"));
}

// guest/init's report of the guest's memory and kernel log, its commands
// replaced by functions of the shell that runs it.
class MemReportTest : public InitWaitsTest {
 protected:
  static constexpr std::string_view kMemLine =
      "MEM total=1 min_avail=1 peak_used=1 peak_shmem=1 samples=1";

  // What mem_report prints with `functions` in place of its commands.
  absl::StatusOr<std::string> Report(std::string_view functions) const {
    if (absl::Status written =
            shell_->WriteFile("memstat", absl::StrCat(kMemLine, "\n"));
        !written.ok()) {
      return written;
    }
    absl::StatusOr<pid_t> shell =
        StartScript(absl::StrCat("MEMSTAT=$WORK/memstat RECLAIM_BASE='0 0'\n"
                                 "MEM_SAMPLER_PID=1\n",
                                 InitFunction("mem_report"), functions,
                                 "\ndmesg() { :; }\n"
                                 "testutil() { echo reclaim_scans=0; }\n"
                                 "mem_report"));
    if (!shell.ok()) return shell.status();
    EXPECT_THAT(Reap(*shell), IsOkAndHolds(0));
    return ReadFileToString(Path("out"));
  }
};

// A sampler killed between truncating its file and writing it leaves it empty.
TEST_F(MemReportTest, ReadsTheLastSampleBeforeItStopsTheSampler) {
  EXPECT_THAT(Report("kill() { : >\"$MEMSTAT\"; }\nkernel_oops() { :; }"),
              IsOkAndHolds(absl::StrCat(kMemLine, " reclaim_scans=0\n")));
}

// One that failed (127: not in the initramfs) scanned nothing, which must not
// pass for a kernel log with no failure in it.
TEST_F(MemReportTest, AFailedScanOfTheKernelLogIsAKernelFailure) {
  for (int status : {1, 127}) {
    EXPECT_THAT(Report(absl::StrCat("kill() { :; }\nkernel_oops() { return ",
                                    status, "; }")),
                IsOkAndHolds(EndsWith(absl::StrCat(
                    "\nKERNEL-OOPS: kernel_oops status ", status, "\n"))));
  }
}

}  // namespace
}  // namespace dcfs
