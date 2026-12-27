// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What guest/init waits on and reports (guest/init_report.h), with the order of
// the events the test's to choose. The programs it runs are fakes
// (fake_tools.cc) but for the ones that wait. Each event is released only after
// the code says it is waiting for it, so a wait that gives up, or that does not
// wait, goes on before the event and fails. Environment, from BUILD.bazel:
// BUSYBOX, FAKE_TOOLS, FLIGHT_RECORDER, TESTUTIL.
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/functional/function_ref.h"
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
#include "test/qemu/guest/init_report.h"
#include "test/qemu/guest/init_tools.h"
#include "test/qemu/test_environment_value.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;

// The mode of the file a spawned process writes its output to.
constexpr mode_t kOutputMode = 0644;
constexpr mode_t kProgramMode = 0755;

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
    ASSERT_OK_AND_ASSIGN(BusyboxShell shell, BusyboxShell::Create({"ls"}));
    shell_ = std::make_unique<BusyboxShell>(std::move(shell));
    ASSERT_OK_AND_ASSIGN(testutil_,
                         syscalls::realpath(TestEnvironmentValue("TESTUTIL")));
    ASSERT_OK_AND_ASSIGN(
        std::string flight_recorder,
        syscalls::realpath(TestEnvironmentValue("FLIGHT_RECORDER")));
    ASSERT_OK_AND_ASSIGN(
        std::string fakes,
        syscalls::realpath(TestEnvironmentValue("FAKE_TOOLS")));
    for (std::string_view name :
         {"flight_recorder", "reboot", "pidof", "tar", "testutil"}) {
      ASSERT_THAT(syscalls::symlink(fakes, Path(absl::StrCat("bin/", name))),
                  IsOk());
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

  InitTools Tools() const { return {Path("bin"), *environment_}; }

  // Makes the program `name` of the guest a script of its shell.
  absl::Status Script(std::string_view name, std::string_view body) const {
    std::string file = absl::StrCat("bin/", name);
    if (absl::Status written = shell_->WriteFile(
            file, absl::StrCat("#!", Path("bin/busybox"), " sh\n", body, "\n"));
        !written.ok()) {
      return written;
    }
    return syscalls::chmod(Path(file), kProgramMode);
  }

  // A process that does `steps` and exits: its pid. guest/init's own work is so
  // one that WaitsIn can see the end of.
  static absl::StatusOr<pid_t> Fork(absl::FunctionRef<void()> steps) {
    absl::StatusOr<pid_t> pid = syscalls::fork();
    if (pid.ok() && *pid == 0) {
      steps();
      syscalls::_exit(0);
    }
    return pid;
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
};

TEST_F(InitWaitsTest, DumpProfilesStopsTheProcessAndWaitsForItsExit) {
  // The instrumented process writes its profile when the test says, and exits.
  ASSERT_OK_AND_ASSIGN(pid_t process,
                       Start({Path("bin/busybox"), "sh", "-c",
                              R"(trap 'echo x >"$WORK/terminated"' TERM
                echo x >"$WORK/ready"
                "$TESTUTIL" waitpath "$WORK/stop"
                echo x >"$WORK/profile")"},
                             Path("process.out")));
  ASSERT_OK_AND_ASSIGN(
      pid_t ready, Start({testutil_, "waitpath", Path("ready")}, Path("out")));
  ASSERT_THAT(Reap(ready), IsOkAndHolds(0));
  ASSERT_THAT(shell_->WriteFile("pid", absl::StrCat(process, "\n")), IsOk());
  ASSERT_OK_AND_ASSIGN(pid_t init, Fork([this] {
                         DumpProfiles(Tools(), {"daemon"}, shell_->work(),
                                      Path("cov.tar"));
                       }));
  EXPECT_THAT(WaitsIn("waitexit", init), IsOkAndHolds(0))
      << "DumpProfiles finished with an instrumented process still running";
  ASSERT_THAT(shell_->WriteFile("stop", ""), IsOk());
  EXPECT_THAT(Reap(process), IsOkAndHolds(0));
  EXPECT_THAT(Reap(init), IsOkAndHolds(0));
  EXPECT_THAT(ReadFileToString(Path("cov.tar")), IsOkAndHolds("complete\n"))
      << "the tar was made before the process wrote its profile";
  EXPECT_THAT(ReadFileToString(Path("terminated")), IsOkAndHolds("x\n"));
}

TEST_F(InitWaitsTest, InitWaitsForTheRootPartitionNode) {
  ASSERT_OK_AND_ASSIGN(pid_t init,
                       Fork([this] { AwaitNode(Tools(), Path("vda1")); }));
  EXPECT_THAT(WaitsIn("waitpath", init), IsOkAndHolds(0))
      << "init went on to mount the root partition before its node existed";
  ASSERT_THAT(shell_->WriteFile("vda1", ""), IsOk());
  EXPECT_THAT(Reap(init), IsOkAndHolds(0));
}

TEST_F(InitWaitsTest,
       FinishDrainsTheConsoleBetweenTheRecorderStopAndTheReboot) {
  Finish(Tools());
  EXPECT_THAT(
      ReadFileToString(Path("calls.log")),
      IsOkAndHolds("flight_recorder stop\nflight_recorder drain\nreboot -f\n"));
}

// The UML runner's own: the busybox's would restart the UML kernel.
TEST_F(InitWaitsTest, FinishRunsTheRebootThatTheRunnerNames) {
  ASSERT_THAT(Script("runners_reboot", R"(echo "$*" >"$WORK/rebooted")"),
              IsOk());
  InitTools tools = Tools();
  tools.Export("DCFS_REBOOT", Path("bin/runners_reboot"));
  Finish(tools);
  EXPECT_THAT(ReadFileToString(Path("rebooted")), IsOkAndHolds("-f\n"));
  EXPECT_THAT(ReadFileToString(Path("calls.log")),
              IsOkAndHolds("flight_recorder stop\nflight_recorder drain\n"));
}

class SamplerTest : public InitWaitsTest {
 protected:
  // The guest's sampler, for which `script` stands in.
  absl::StatusOr<MemorySampler> StartSampler(std::string_view script) const {
    if (absl::Status made = Script("mem_sampler", script); !made.ok()) {
      return made;
    }
    return MemorySampler::Start(Tools(), Path("memstat"), /*slow=*/true,
                                {"0", "daemon"});
  }
};

// A sampler killed between truncating its file and writing it leaves it empty.
TEST_F(SamplerTest, TheLastLineIsReadBeforeTheSamplerIsStopped) {
  ASSERT_OK_AND_ASSIGN(MemorySampler sampler, StartSampler(R"(
      trap ': >"$WORK/memstat"; exit' TERM
      echo "MEM total=1 samples=1" >"$WORK/memstat"
      echo "$*" >"$WORK/arguments"
      echo first
      "$TESTUTIL" waitpath "$WORK/never" & wait)"));
  EXPECT_EQ(sampler.LastLine(), "MEM total=1 samples=1");
  EXPECT_THAT(ReadFileToString(Path("memstat")), IsOkAndHolds(""))
      << "the sampler was not stopped";
  EXPECT_THAT(ReadFileToString(Path("arguments")),
              IsOkAndHolds(absl::StrCat("--announce --slow ", Path("memstat"),
                                        " 0 daemon\n")));
}

// A test shorter than the first sample: the report waits for the sample.
TEST_F(SamplerTest, AFirstLineThatIsLateIsWaitedFor) {
  ASSERT_OK_AND_ASSIGN(MemorySampler sampler, StartSampler(R"(
      echo waiting sample >>"$WORK/waiting.log"
      "$TESTUTIL" waitpath "$WORK/go"
      echo "MEM late" >"$WORK/memstat"
      echo first
      exec "$TESTUTIL" waitpath "$WORK/never")"));
  EXPECT_THAT(WaitsIn("sample", syscalls::getpid()), IsOkAndHolds(0));
  ASSERT_THAT(shell_->WriteFile("go", ""), IsOk());
  EXPECT_EQ(sampler.LastLine(), "MEM late");
}

TEST_F(SamplerTest, ASamplerThatDiesWithoutALineLeavesNone) {
  ASSERT_OK_AND_ASSIGN(MemorySampler sampler, StartSampler("exit 1"));
  EXPECT_EQ(sampler.LastLine(), "");
}

// One that failed (127: not in the initramfs) scanned nothing, which must not
// pass for a kernel log with no failure in it.
TEST_F(InitWaitsTest, AFailedScanOfTheKernelLogIsAKernelFailure) {
  EXPECT_EQ(ScanKernelLog(Tools()), "KERNEL-OOPS: kernel_oops status 127");
  ASSERT_THAT(Script("kernel_oops", "exit 1"), IsOk());
  EXPECT_EQ(ScanKernelLog(Tools()), "KERNEL-OOPS: kernel_oops status 1");
}

TEST_F(InitWaitsTest, AScanThatWorksAddsNoLine) {
  ASSERT_THAT(Script("kernel_oops", "exit 0"), IsOk());
  EXPECT_EQ(ScanKernelLog(Tools()), "");
}

}  // namespace
}  // namespace dcfs
