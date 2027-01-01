// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tests of the runner that starts child processes, over a program of ours
// (fake_program_main.cc).
#include "weakens/process_runner.h"

#include <fcntl.h>
#include <sys/types.h>

#include <string>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "weakens/command_runner.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::HasSubstr;

// The modes of the programs, directories and data files the tests make. chosen:
// the usual ones, rwxr-xr-x for an executable and rw-r--r-- for data.
constexpr mode_t kExecutableMode = 0755;
constexpr mode_t kDataMode = 0644;

// Where fake_program is, from the directory that a test starts in.
constexpr char kPrograms[] = "weakens";

// Runs fake_program with `arguments`.
absl::StatusOr<CommandResult> RunFake(std::vector<std::string> arguments) {
  ProcessRunner runner(kPrograms);
  arguments.insert(arguments.begin(), "fake_program");
  return runner.Run(arguments);
}

TEST(ProcessRunnerTest, FindsTheProgramOnThePath) {
  ProcessRunner runner(absl::StrCat("/nonexistent:", kPrograms));
  std::vector<std::string> argv = {"fake_program", "say", "hi"};
  ASSERT_OK_AND_ASSIGN(CommandResult result, runner.Run(argv));
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_EQ(result.output, "hi\n");
}

TEST(ProcessRunnerTest, AnAbsolutePathIsNotSearched) {
  ASSERT_OK_AND_ASSIGN(std::string directory, bedrock::syscalls::getcwd());
  ProcessRunner runner("/nonexistent");
  std::vector<std::string> argv = {
      absl::StrCat(directory, "/", kPrograms, "/fake_program"), "say",
      "direct"};
  ASSERT_OK_AND_ASSIGN(CommandResult result, runner.Run(argv));
  EXPECT_EQ(result.output, "direct\n");
}

TEST(ProcessRunnerTest, TheProgramStartsInTheDirectory) {
  ProcessRunner runner("/nonexistent", kPrograms);
  std::vector<std::string> argv = {"./fake_program", "say", "here"};
  ASSERT_OK_AND_ASSIGN(CommandResult result, runner.Run(argv));
  EXPECT_EQ(result.output, "here\n");
}

TEST(ProcessRunnerTest, ExitCodeAndBothStreams) {
  ASSERT_OK_AND_ASSIGN(CommandResult result,
                       RunFake({"both", "out", "err", "3"}));
  EXPECT_EQ(result.exit_code, 3);
  EXPECT_EQ(result.output, "out\nerr\n");
}

TEST(ProcessRunnerTest, ADeathBySignalIsExitCode128PlusTheSignal) {
  ASSERT_OK_AND_ASSIGN(CommandResult result, RunFake({"die"}));
  EXPECT_EQ(result.exit_code, 128 + 9);
}

TEST(ProcessRunnerTest, OutputLargerThanAPipeBufferIsAllRead) {
  ASSERT_OK_AND_ASSIGN(CommandResult result, RunFake({"fill", "300000"}));
  EXPECT_EQ(result.output.size(), 300000u);
}

TEST(ProcessRunnerTest, AProgramNotOnThePathIsNotFound) {
  ProcessRunner runner(kPrograms);
  std::vector<std::string> argv = {"no-such-program-here"};
  EXPECT_THAT(runner.Run(argv), StatusIs(absl::StatusCode::kNotFound,
                                         HasSubstr("no-such-program-here")));
}

TEST(ProcessRunnerTest, NoProgramIsAnError) {
  ProcessRunner runner(kPrograms);
  EXPECT_THAT(runner.Run({}), StatusIs(absl::StatusCode::kInvalidArgument));
}

// A warning of git, as of a slow `git fetch`, is no part of its answer. What it
// says of a fatal error is.
// No proof, and none tried: it starts a program and reads what that wrote to
// two files, and no prover of ours has a model of fork(2) and execve(2).
TEST(ProcessRunnerTest, GitsErrorsAreOfItsOutputOnlyIfTheyAreFatal) {
  ASSERT_OK_AND_ASSIGN(std::string directory, bedrock::syscalls::getcwd());
  ASSERT_OK_AND_ASSIGN(
      std::string link,
      bedrock::syscalls::mkdtemp(::testing::TempDir() + "/git.XXXXXX"));
  ASSERT_THAT(bedrock::syscalls::symlink(
                  absl::StrCat(directory, "/", kPrograms, "/fake_program"),
                  link + "/git"),
              IsOk());
  ProcessRunner runner(link);
  for (std::string code : {"0", "1", "127"}) {
    std::vector<std::string> argv = {"git", "both", "answer", "warning", code};
    ASSERT_OK_AND_ASSIGN(CommandResult result, runner.Run(argv));
    EXPECT_EQ(result.output, "answer\n") << code;
  }
  std::vector<std::string> argv = {"git", "both", "answer", "fatal", "128"};
  ASSERT_OK_AND_ASSIGN(CommandResult result, runner.Run(argv));
  EXPECT_EQ(result.exit_code, kGitFatal);
  EXPECT_EQ(result.output, "answer\nfatal\n");
}

// A directory of /tmp holding what a test makes.
class ResolveTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(dir_, bedrock::syscalls::mkdtemp(::testing::TempDir() +
                                                          "/resolve.XXXXXX"));
  }
  void TearDown() override {
    EXPECT_THAT(bedrock::syscalls::chdir("/"), absl_testing::IsOk());
  }

  // Makes `dir_/name` a file with `mode`.
  void MakeFile(const std::string &name, mode_t mode) {
    ASSERT_OK_AND_ASSIGN(
        bedrock::FileDescriptor fd,
        bedrock::BackingOpenat(bedrock::DirFd::kCwd, dir_ + "/" + name,
                               O_CREAT | O_WRONLY, mode));
    ASSERT_THAT(bedrock::BackingFchmod(fd, mode), IsOk());
  }

  std::string dir_;
};

TEST_F(ResolveTest, AProgramThatCannotBeExecutedExits127) {
  MakeFile("data", kDataMode);
  ProcessRunner runner(kPrograms);
  std::vector<std::string> argv = {dir_ + "/data"};
  ASSERT_OK_AND_ASSIGN(CommandResult result, runner.Run(argv));
  EXPECT_EQ(result.exit_code, 127);
}

TEST_F(ResolveTest, AnEmptyComponentOfThePathIsTheCurrentDirectory) {
  MakeFile("prog", kExecutableMode);
  ASSERT_THAT(bedrock::syscalls::chdir(dir_), IsOk());
  ASSERT_OK_AND_ASSIGN(std::string found,
                       ResolveProgram("prog", "/nonexistent::/other"));
  EXPECT_EQ(found, "./prog");
}

TEST_F(ResolveTest, ANameWithASlashIsReturnedAsGiven) {
  ASSERT_OK_AND_ASSIGN(std::string found,
                       ResolveProgram("./x", "/nonexistent"));
  EXPECT_EQ(found, "./x");
}

TEST_F(ResolveTest, AFileThatIsNotExecutableIsSkipped) {
  ASSERT_THAT(bedrock::BackingMkdirat(bedrock::DirFd::kCwd, dir_ + "/a",
                                      kExecutableMode),
              IsOk());
  ASSERT_THAT(bedrock::BackingMkdirat(bedrock::DirFd::kCwd, dir_ + "/b",
                                      kExecutableMode),
              IsOk());
  MakeFile("a/prog", kDataMode);
  MakeFile("b/prog", kExecutableMode);
  ASSERT_OK_AND_ASSIGN(std::string found,
                       ResolveProgram("prog", dir_ + "/a:" + dir_ + "/b"));
  EXPECT_EQ(found, dir_ + "/b/prog");
}

TEST_F(ResolveTest, ADirectoryOfThatNameIsSkipped) {
  ASSERT_THAT(bedrock::BackingMkdirat(bedrock::DirFd::kCwd, dir_ + "/a",
                                      kExecutableMode),
              IsOk());
  ASSERT_THAT(bedrock::BackingMkdirat(bedrock::DirFd::kCwd, dir_ + "/a/prog",
                                      kExecutableMode),
              IsOk());
  ASSERT_THAT(bedrock::BackingMkdirat(bedrock::DirFd::kCwd, dir_ + "/b",
                                      kExecutableMode),
              IsOk());
  MakeFile("b/prog", kExecutableMode);
  ASSERT_OK_AND_ASSIGN(std::string found,
                       ResolveProgram("prog", dir_ + "/a:" + dir_ + "/b"));
  EXPECT_EQ(found, dir_ + "/b/prog");
}

TEST_F(ResolveTest, ADirectoryThatDoesNotExistIsSkipped) {
  MakeFile("prog", kExecutableMode);
  ASSERT_OK_AND_ASSIGN(std::string found,
                       ResolveProgram("prog", "/nonexistent:" + dir_));
  EXPECT_EQ(found, dir_ + "/prog");
}

}  // namespace
}  // namespace groundrules
