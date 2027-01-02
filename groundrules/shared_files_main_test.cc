// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The command (groundrules/shared_files_main.cc), run on files of its own. What
// it says and writes is for a person and for git.
// No proof, and none tried: every claim is about files and a process.
#include <sys/wait.h>

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

constexpr char kTool[] = "groundrules/shared_files";

struct Result {
  int exit_code;
  std::string output;
};

Result RunTool(const std::vector<std::string> &arguments) {
  std::vector<std::string> argv = {kTool, "//:shared_update"};
  argv.insert(argv.end(), arguments.begin(), arguments.end());
  absl::StatusOr<bedrock::ProgramRun> run =
      bedrock::RunProgram(kTool, argv, bedrock::Capture::kOutput);
  if (!run.ok()) return {.exit_code = -1, .output = run.status().ToString()};
  return {.exit_code = WEXITSTATUS(run->wait_status), .output = run->output};
}

class SharedFilesMainTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(root_, dcfs::ScriptNewDirectory("checkout"));
    ASSERT_OK_AND_ASSIGN(built_, dcfs::ScriptNewDirectory("built"));
    ASSERT_THAT(dcfs::ScriptWriteFile(At("MODULE.bazel"), ""), IsOk());
    ASSERT_THAT(dcfs::ScriptWriteFile(Built("a"), "one\ntwo\n"), IsOk());
    ASSERT_THAT(dcfs::ScriptWriteFile(Built("b"), "b\n"), IsOk());
  }

  std::string At(std::string_view name) const {
    return absl::StrCat(root_, "/", name);
  }
  std::string Built(std::string_view name) const {
    return absl::StrCat(built_, "/", name);
  }
  // The argument for a copy, at `copy`, of the built file `name`.
  std::string File(std::string_view copy, std::string_view name) const {
    return absl::StrCat(copy, "=", Built(name));
  }

  std::string root_;
  std::string built_;
};

TEST_F(SharedFilesMainTest, CheckNamesEachCopyThatIsStaleOrMissing) {
  ASSERT_THAT(dcfs::ScriptWriteFile(At("a"), "one\nTWO\n"), IsOk());
  ASSERT_THAT(dcfs::ScriptWriteFile(At("b"), "b\n"), IsOk());
  Result result = RunTool(
      {"check", File(At("a"), "a"), File(At("b"), "b"), File(At("none"), "b")});
  EXPECT_EQ(result.exit_code, 1);
  EXPECT_EQ(result.output,
            absl::StrCat("shared_files: FAILED_PRECONDITION: ", At("a"),
                         " differs at line 2; ", At("none"),
                         " is missing; fix: bazel run //:shared_update -- "
                         "\"$PWD\"\n"));
}

TEST_F(SharedFilesMainTest, CheckWantsTheImportBeforeTheProjectsOwnFlags) {
  ASSERT_THAT(dcfs::ScriptWriteFile(At("bedrock.bazelrc"), "b\n"), IsOk());
  ASSERT_THAT(dcfs::ScriptWriteFile(At("b"), "b\n"), IsOk());
  std::vector<std::string> check = {"check", File(At("b"), "b"),
                                    File(At("bedrock.bazelrc"), "b")};
  constexpr std::string_view kImport = "import %workspace%/bedrock.bazelrc\n";
  ASSERT_THAT(dcfs::ScriptWriteFile(
                  At(".bazelrc"), absl::StrCat("# Ours.\n\n", kImport, "a\n")),
              IsOk());
  Result current = RunTool(check);
  EXPECT_EQ(current.exit_code, 0);
  EXPECT_THAT(current.output, IsEmpty());
  for (std::string_view text : {"", "build -k\n", "# none\n"}) {
    ASSERT_THAT(
        dcfs::ScriptWriteFile(At(".bazelrc"), text == "build -k\n"
                                                  ? absl::StrCat(text, kImport)
                                                  : std::string(text)),
        IsOk());
    Result result = RunTool(check);
    EXPECT_EQ(result.exit_code, 1) << text;
    EXPECT_THAT(result.output, HasSubstr("put the line `import")) << text;
  }
}

TEST_F(SharedFilesMainTest, UpdateWritesWhatDiffersAndNamesIt) {
  ASSERT_THAT(dcfs::ScriptWriteFile(At("b"), "b\n"), IsOk());
  Result result = RunTool(
      {"update", File("x/y/a", "a"), File("x/b", "b"), File("b", "b"), root_});
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_EQ(result.output, "x/y/a\nx/b\n");
  EXPECT_THAT(bedrock::ReadFileToString(At("x/y/a")),
              IsOkAndHolds("one\ntwo\n"));
  EXPECT_THAT(bedrock::ReadFileToString(At("x/b")), IsOkAndHolds("b\n"));
}

TEST_F(SharedFilesMainTest, UpdateRefusesADirectoryThatIsNoProject) {
  Result result = RunTool({"update", File("a", "a"), built_});
  EXPECT_EQ(result.exit_code, 1);
  EXPECT_THAT(result.output, HasSubstr("is not the root of a project; fix: "
                                       "bazel run //:shared_update"));
}

// A file is in the way of the directory.
TEST_F(SharedFilesMainTest, UpdateFailsWhereItCannotWrite) {
  ASSERT_THAT(dcfs::ScriptWriteFile(At("b"), "b\n"), IsOk());
  Result result = RunTool({"update", File("b/a", "a"), root_});
  EXPECT_EQ(result.exit_code, 1);
  EXPECT_THAT(result.output, HasSubstr("b/a"));
}

// Each is a directory, or not there.
TEST_F(SharedFilesMainTest, FailsWhereItCannotRead) {
  ASSERT_THAT(dcfs::ScriptWriteFile(At("bedrock.bazelrc"), "b\n"), IsOk());
  ASSERT_THAT(
      bedrock::BackingMkdirat(bedrock::DirFd::kCwd, At(".bazelrc"), 0755),
      IsOk());
  for (const std::vector<std::string> &arguments :
       std::vector<std::vector<std::string>>{
           {"check", File(built_, "a")},
           {"check", File(At("a"), "none")},
           {"check", File(At("bedrock.bazelrc"), "b")},
           {"update", File("a", "none"), root_}}) {
    EXPECT_EQ(RunTool(arguments).exit_code, 1);
  }
}

TEST_F(SharedFilesMainTest, RefusesOtherArguments) {
  for (const std::vector<std::string> &arguments :
       std::vector<std::vector<std::string>>{{}, {"other"}}) {
    Result result = RunTool(arguments);
    EXPECT_EQ(result.exit_code, 1);
    EXPECT_THAT(result.output, HasSubstr("usage: "));
  }
  // `bazel run //:shared_update` without the directory.
  for (const std::vector<std::string> &arguments :
       std::vector<std::vector<std::string>>{
           {"check", "a"}, {"update", "a", root_}, {"update"}}) {
    EXPECT_EQ(RunTool(arguments).exit_code, 1);
  }
}

}  // namespace
}  // namespace groundrules
