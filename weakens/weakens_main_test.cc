// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The command's exit contract (tools/weakens_main.cc), over a fake git on PATH.
#include <fcntl.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "weakens/command_runner.h"
#include "weakens/process_runner.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOk;
using ::testing::HasSubstr;
using ::testing::Not;

// A path in the directory of this test, which the fake git finds too: it is
// started with the tool's environment.
std::string InTemp(std::string_view name) {
  return absl::StrCat(::testing::TempDir(), name);
}

constexpr char kTool[] = "weakens/weakens_tool";
std::string FakeBin() { return InTemp("weakens-bin"); }
std::string Workspace() { return InTemp("weakens-workspace"); }
std::string OtherWorkspace() { return InTemp("weakens-other"); }
std::string CallsFile() { return InTemp("weakens-calls"); }
std::string Diff() { return InTemp("weakens-diff"); }
std::string Message() { return InTemp("weakens-message"); }
// chosen: the usual executable/directory mode, rwxr-xr-x.
constexpr mode_t kExecutableMode = 0755;

std::string HasBase() { return InTemp("weakens-has-base"); }
// What the fake git shows for each file of a revision.
std::string Shown() { return InTemp("weakens-shown"); }
// The letters and the paths of the files that the fake git says changed.
std::string Changed() { return InTemp("weakens-changed"); }
std::string GitFails() { return InTemp("weakens-git-fails"); }
constexpr char kDeletedTest[] =
    "diff --git a/dcfs/x_test.cc b/dcfs/x_test.cc\n"
    "--- a/dcfs/x_test.cc\n"
    "+++ b/dcfs/x_test.cc\n"
    "@@ -1 +0,0 @@\n"
    "-TEST(Suite, Removed) {}\n";

absl::Status WriteExecutable(const std::string &path, std::string_view text) {
  ASSIGN_OR_RETURN(
      bedrock::FileDescriptor fd,
      bedrock::BackingOpenat(bedrock::DirFd::kCwd, path,
                             O_CREAT | O_TRUNC | O_WRONLY, kExecutableMode));
  RETURN_IF_ERROR(bedrock::BackingWrite(fd, text.data(), text.size()).status());
  return bedrock::BackingFchmod(fd, kExecutableMode);
}

absl::StatusOr<std::string> ReadFile(const std::string &path) {
  ASSIGN_OR_RETURN(
      bedrock::FileDescriptor fd,
      bedrock::BackingOpenat(bedrock::DirFd::kCwd, path, O_RDONLY));
  return bedrock::ReadAll(fd);
}

// Invoked through the git symlink, this executable answers a one-commit slice.
absl::Status FakeGit(std::string_view command) {
  if (bedrock::syscalls::stat(GitFails()).ok()) {
    return bedrock::InternalErrorBuilder() << "git failed";
  }
  ASSIGN_OR_RETURN(std::string cwd, bedrock::syscalls::getcwd());
  ASSIGN_OR_RETURN(
      bedrock::FileDescriptor fd,
      bedrock::BackingOpenat(bedrock::DirFd::kCwd, CallsFile(),
                             O_CREAT | O_APPEND | O_WRONLY, kExecutableMode));
  std::string call = absl::StrCat("git ", command, " (in ", cwd, ")\n");
  RETURN_IF_ERROR(bedrock::BackingWrite(fd, call.data(), call.size()).status());
  if (command == "rev-parse") {
    absl::PrintF("aaaa\n");
    return absl::OkStatus();
  }
  if (command == "rev-list") {
    // A range from a base has a commit; one from its only commit, no more.
    if (bedrock::syscalls::stat(HasBase()).ok()) absl::PrintF("bbbb\n");
    return absl::OkStatus();
  }
  if (command == "merge-base") {
    absl::PrintF("cccc\n");
    return WriteExecutable(HasBase(), "");
  }
  if (command == "show") {
    ASSIGN_OR_RETURN(std::string text, ReadFile(Shown()));
    absl::PrintF("%s", text);
    return absl::OkStatus();
  }
  if (command == "diff") {
    ASSIGN_OR_RETURN(std::string text, ReadFile(Changed()));
    absl::PrintF("%s", text);
    return absl::OkStatus();
  }
  ASSIGN_OR_RETURN(std::string text,
                   ReadFile(command == "diff-tree" ? Diff() : Message()));
  absl::PrintF("%s", text);
  return absl::OkStatus();
}

class MainTest : public ::testing::Test {
 protected:
  void SetUp() override {
    // They may remain from an earlier case.
    bedrock::RemoveAll(FakeBin());
    ASSERT_THAT(bedrock::BackingMkdirat(bedrock::DirFd::kCwd, FakeBin(),
                                        kExecutableMode),
                IsOk());
    bedrock::RemoveAll(Workspace());
    ASSERT_THAT(bedrock::BackingMkdirat(bedrock::DirFd::kCwd, Workspace(),
                                        kExecutableMode),
                IsOk());
    bedrock::RemoveAll(OtherWorkspace());
    ASSERT_THAT(bedrock::BackingMkdirat(bedrock::DirFd::kCwd, OtherWorkspace(),
                                        kExecutableMode),
                IsOk());
    bedrock::RemoveAll(CallsFile());
    bedrock::RemoveAll(GitFails());
    bedrock::RemoveAll(HasBase());
    std::string git = absl::StrCat(FakeBin(), "/git");
    ASSERT_OK_AND_ASSIGN(std::string executable,
                         bedrock::syscalls::readlink("/proc/self/exe"));
    ASSERT_THAT(bedrock::syscalls::symlink(executable, git), IsOk());
    ASSERT_THAT(WriteExecutable(Diff(), ""), IsOk());
    ASSERT_THAT(WriteExecutable(Changed(), ""), IsOk());
    ASSERT_THAT(WriteExecutable(Shown(), "# no line\n"), IsOk());
    ASSERT_THAT(WriteExecutable(Message(), "process: remove test\n"), IsOk());
  }

  static absl::StatusOr<CommandResult> Tool(
      const std::vector<std::string> &flags) {
    std::vector<std::string> argv = {
        "env", absl::StrCat("PATH=", FakeBin(), ":/bin"),
        absl::StrCat("BUILD_WORKSPACE_DIRECTORY=", Workspace()), kTool};
    argv.insert(argv.end(), flags.begin(), flags.end());
    ProcessRunner runner("/bin");
    return runner.Run(argv);
  }

  // The tool without BUILD_WORKSPACE_DIRECTORY and with `env` added. The rest
  // of the environment stays: it holds LLVM_PROFILE_FILE, which the coverage
  // run reads the tool's profile from.
  static absl::StatusOr<CommandResult> ToolWithEnv(
      const std::vector<std::string> &env,
      const std::vector<std::string> &flags) {
    std::vector<std::string> argv = {"env", "-u", "BUILD_WORKSPACE_DIRECTORY"};
    argv.insert(argv.end(), env.begin(), env.end());
    argv.emplace_back(absl::StrCat("PATH=", FakeBin(), ":/bin"));
    argv.emplace_back(kTool);
    argv.insert(argv.end(), flags.begin(), flags.end());
    ProcessRunner runner("/bin");
    return runner.Run(argv);
  }

  static absl::StatusOr<std::string> Calls() { return ReadFile(CallsFile()); }
};

TEST_F(MainTest, AnAcceptedSliceExitsZeroAndPrintsTheReport) {
  ASSERT_OK_AND_ASSIGN(CommandResult result, Tool({"--first=A", "--last=B"}));
  EXPECT_EQ(result.exit_code, 0) << result.output;
  EXPECT_THAT(result.output, HasSubstr("weakens: ACCEPTED"));
  EXPECT_THAT(result.output, HasSubstr("slice: aaaa..aaaa"));
  EXPECT_THAT(result.output, HasSubstr("no findings"));
  ASSERT_OK_AND_ASSIGN(std::string calls, Calls());
  EXPECT_THAT(calls, HasSubstr(absl::StrCat("(in ", Workspace(), ")")));
}

TEST_F(MainTest, ADeletedTestWithoutATrailerExitsThree) {
  ASSERT_THAT(WriteExecutable(Diff(), kDeletedTest), IsOk());
  ASSERT_OK_AND_ASSIGN(CommandResult result, Tool({"--first=A", "--last=B"}));
  EXPECT_EQ(result.exit_code, 3) << result.output;
  EXPECT_THAT(result.output, HasSubstr("weakens: REJECTED"));
  EXPECT_THAT(result.output, HasSubstr("deleted test case: Suite.Removed"));
}

TEST_F(MainTest, TheWorkspaceFlagOverridesTheEnvironmentAndKeepsTheRefusal) {
  ASSERT_THAT(WriteExecutable(Diff(), kDeletedTest), IsOk());
  ASSERT_OK_AND_ASSIGN(CommandResult result,
                       Tool({"--first=A", "--last=B",
                             absl::StrCat("--workspace=", OtherWorkspace())}));
  EXPECT_EQ(result.exit_code, 3) << result.output;
  EXPECT_THAT(result.output, HasSubstr("weakens: REJECTED"));
  ASSERT_OK_AND_ASSIGN(std::string calls, Calls());
  EXPECT_THAT(calls, HasSubstr(absl::StrCat("(in ", OtherWorkspace(), ")")));
  EXPECT_THAT(calls, Not(HasSubstr(absl::StrCat("(in ", Workspace(), ")"))));
}

TEST_F(MainTest, AWeakensTrailerWithAReasonExitsZero) {
  ASSERT_THAT(WriteExecutable(Diff(), kDeletedTest), IsOk());
  ASSERT_THAT(
      WriteExecutable(Message(),
                      "process: remove test\n\nWeakens: duplicate case\n"),
      IsOk());
  ASSERT_OK_AND_ASSIGN(CommandResult result, Tool({"--first=A", "--last=B"}));
  EXPECT_EQ(result.exit_code, 0) << result.output;
  EXPECT_THAT(result.output, HasSubstr("weakens: ACCEPTED"));
  EXPECT_THAT(result.output, HasSubstr("Weakens: duplicate case"));
}

// No proof, and none tried: it starts the tool, which reads what git prints.
TEST_F(MainTest, ANewTestThatIsNoProofAndSaysNoReasonExitsThree) {
  using std::string_view_literals::operator""sv;
  ASSERT_THAT(WriteExecutable(Changed(), "A\0x_test.cc\0"sv), IsOk());
  ASSERT_THAT(WriteExecutable(Shown(), "TEST(S, A) { a(); }\n"), IsOk());
  ASSERT_OK_AND_ASSIGN(CommandResult refused, Tool({"--first=A", "--last=B"}));
  EXPECT_EQ(refused.exit_code, 3) << refused.output;
  EXPECT_THAT(refused.output, HasSubstr("weakens: ACCEPTED"));
  EXPECT_THAT(refused.output, HasSubstr("x_test.cc:1: the new test S.A"));

  ASSERT_THAT(
      WriteExecutable(Shown(), "// No proof: tried it.\nTEST(S, A) { a(); }\n"),
      IsOk());
  ASSERT_OK_AND_ASSIGN(CommandResult accepted, Tool({"--first=A", "--last=B"}));
  EXPECT_EQ(accepted.exit_code, 0) << accepted.output;
}

TEST_F(MainTest, AMessageFileIsJudgedInPlaceOfTheCommitsMessages) {
  ASSERT_THAT(WriteExecutable(Diff(), kDeletedTest), IsOk());
  ASSERT_THAT(WriteExecutable(Message(), "x\n\nWeakens: a commit's own\n"),
              IsOk());
  std::string file = InTemp("weakens-squash");
  std::string flag = absl::StrCat("--message_file=", file);
  ASSERT_THAT(WriteExecutable(file, "Remove a test\n"), IsOk());
  ASSERT_OK_AND_ASSIGN(CommandResult silent,
                       Tool({"--base=M", "--last=B", flag}));
  ASSERT_THAT(WriteExecutable(file, "Remove it\n\nWeakens: a duplicate\n"),
              IsOk());
  ASSERT_OK_AND_ASSIGN(CommandResult waived,
                       Tool({"--base=M", "--last=B", flag}));

  EXPECT_EQ(silent.exit_code, 3) << silent.output;
  EXPECT_EQ(waived.exit_code, 0) << waived.output;
  EXPECT_THAT(waived.output, HasSubstr("Weakens: a duplicate"));
}

TEST_F(MainTest, AMessageFileThatIsMissingIsNoVerdictExitTwo) {
  ASSERT_OK_AND_ASSIGN(
      CommandResult result,
      Tool({"--base=M", "--last=B",
            absl::StrCat("--message_file=", InTemp("no-such-file"))}));
  EXPECT_EQ(result.exit_code, 2) << result.output;
  EXPECT_THAT(result.output, Not(HasSubstr("ACCEPTED")));
}

TEST_F(MainTest, TheConfigFlagNamesAFileOfTheRepository) {
  ASSERT_THAT(WriteExecutable(Shown(), "what\n"), IsOk());
  ASSERT_OK_AND_ASSIGN(CommandResult result, Tool({"--first=A", "--last=B",
                                                   "--config=a/weakens.conf"}));
  EXPECT_EQ(result.exit_code, 2) << result.output;
  EXPECT_THAT(result.output, HasSubstr("a/weakens.conf line 1"));
}

TEST_F(MainTest, NoWorkspaceAnywhereChecksTheCurrentDirectory) {
  // A variable that only starts with the name is not the variable.
  ASSERT_OK_AND_ASSIGN(CommandResult result,
                       ToolWithEnv({"BUILD_WORKSPACE_DIRECTORY_X=/nowhere"},
                                   {"--first=A", "--last=B"}));
  EXPECT_EQ(result.exit_code, 0) << result.output;
  EXPECT_THAT(result.output, HasSubstr("weakens: ACCEPTED"));
  ASSERT_OK_AND_ASSIGN(std::string calls, Calls());
  EXPECT_THAT(calls, Not(HasSubstr("/nowhere")));
}

TEST_F(MainTest, AWorkspaceThatCannotBeEnteredIsNoVerdictExitTwo) {
  ASSERT_OK_AND_ASSIGN(
      CommandResult result,
      Tool({"--first=A", "--last=B", "--workspace=/tmp/weakens-missing"}));
  EXPECT_EQ(result.exit_code, 2) << result.output;
  EXPECT_THAT(result.output, HasSubstr("/tmp/weakens-missing"));
  EXPECT_THAT(result.output, Not(HasSubstr("ACCEPTED")));
}

TEST_F(MainTest, AMissingFirstIsNoVerdictExitTwo) {
  ASSERT_OK_AND_ASSIGN(CommandResult result, Tool({"--last=B"}));
  EXPECT_EQ(result.exit_code, 2) << result.output;
  EXPECT_THAT(result.output, HasSubstr("the slice's commits must be named"));
  EXPECT_THAT(result.output, Not(HasSubstr("ACCEPTED")));
}

TEST_F(MainTest, APositionalArgumentIsAUsageErrorExitTwo) {
  ASSERT_OK_AND_ASSIGN(CommandResult result,
                       Tool({"--first=A", "--last=B", "stray"}));
  EXPECT_EQ(result.exit_code, 2) << result.output;
  EXPECT_THAT(result.output, HasSubstr("usage: weakens_tool"));
}

TEST_F(MainTest, AnUnknownFlagIsAbseilsExitOne) {
  ASSERT_OK_AND_ASSIGN(CommandResult result, Tool({"--bogus"}));
  EXPECT_EQ(result.exit_code, 1) << result.output;
}

TEST_F(MainTest, AFailingGitIsNoVerdictNeverAPass) {
  ASSERT_THAT(WriteExecutable(GitFails(), ""), IsOk());
  ASSERT_OK_AND_ASSIGN(CommandResult result, Tool({"--first=A", "--last=B"}));
  EXPECT_EQ(result.exit_code, 2) << result.output;
  EXPECT_THAT(result.output, HasSubstr("git failed"));
  EXPECT_THAT(result.output, Not(HasSubstr("ACCEPTED")));
}

// No proof, and none tried: it starts the tool, which starts git.
TEST_F(MainTest, AGitThatCannotNameTheChangedFilesIsNoVerdict) {
  bedrock::RemoveAll(Changed());
  ASSERT_OK_AND_ASSIGN(CommandResult result, Tool({"--first=A", "--last=B"}));
  EXPECT_EQ(result.exit_code, 2) << result.output;
  EXPECT_THAT(result.output, HasSubstr("git diff --name-status"));
  EXPECT_THAT(result.output, Not(HasSubstr("ACCEPTED")));
}

}  // namespace
}  // namespace groundrules

// The fake git shares the test executable so the guest needs no interpreter.
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc escapes.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  // The one place argv gets a length (bedrock/span_of.h).
  std::span<char *> argv_span =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  std::vector<std::string> args(argv_span.begin(), argv_span.end());
  if (args.front() == "git") {
    absl::Status result = groundrules::FakeGit(args[1]);
    if (!result.ok()) {
      absl::FPrintF(stderr, "%s\n", result.ToString());
      return 1;
    }
    return 0;
  }
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
