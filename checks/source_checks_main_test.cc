// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The command's exit contract (checks/source_checks_main.cc), run with files
// of its own.
#include <sys/wait.h>

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOk;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

constexpr char kTool[] = "checks/source_checks";

// The tool's exit status and what it printed.
struct Result {
  int exit_code;
  std::string output;
};

Result RunTool(const std::vector<std::string> &arguments) {
  std::vector<std::string> argv = {kTool};
  argv.insert(argv.end(), arguments.begin(), arguments.end());
  absl::StatusOr<bedrock::ProgramRun> run =
      bedrock::RunProgram(kTool, argv, bedrock::Capture::kOutput);
  if (!run.ok()) return {.exit_code = -1, .output = run.status().ToString()};
  return {.exit_code = WEXITSTATUS(run->wait_status), .output = run->output};
}

// The path of a file `name` that holds `text`.
std::string FileWith(std::string_view name, std::string_view text) {
  std::string path = absl::StrCat(::testing::TempDir(), name);
  EXPECT_THAT(bedrock::WriteStringToFile(path, text), IsOk());
  return path;
}

TEST(SourceChecksMainTest, AcceptedFilesExitZeroAndPrintNothing) {
  Result result =
      RunTool({FileWith("good.h", "int a;\n"), FileWith("good.c", "int b;\n")});
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_THAT(result.output, IsEmpty());
}

TEST(SourceChecksMainTest, ARefusedFileExitsThreeWithItsRefusal) {
  std::string bad = FileWith("bad.cc", "// This cannot happen.\n");
  Result result = RunTool({FileWith("good.h", "int a;\n"), bad});
  EXPECT_EQ(result.exit_code, 3);
  EXPECT_THAT(result.output, HasSubstr(absl::StrCat(bad, ":1: says that")));
}

TEST(SourceChecksMainTest, NoVerdictExitsTwo) {
  std::string missing = absl::StrCat(::testing::TempDir(), "missing.cc");
  Result unread = RunTool({missing});
  EXPECT_EQ(unread.exit_code, 2);
  EXPECT_THAT(unread.output, HasSubstr(missing));

  Result other = RunTool({FileWith("notes.md", "This cannot happen.\n")});
  EXPECT_EQ(other.exit_code, 2);
  EXPECT_THAT(other.output, HasSubstr("notes.md is not a .cc"));

  EXPECT_EQ(RunTool({}).exit_code, 2);
}

// No proof: it is about a program that runs. None was tried.
TEST(SourceChecksMainTest, AFileOfALibraryHasNoMainWithAFlag) {
  std::string both = FileWith("main.cc",
                              "ABSL_FLAG(int, x, 0, \"x\");\n"
                              "int main() { return 0; }\n");
  EXPECT_EQ(RunTool({both}).exit_code, 0);
  Result result = RunTool({"--library=//lib:a", both});
  EXPECT_EQ(result.exit_code, 3);
  EXPECT_THAT(result.output, HasSubstr("the cc_library //lib:a; fix: "));
}

TEST(SourceChecksMainTest, OnlyAcceptedFilesAreStamped) {
  std::string stamp = absl::StrCat(::testing::TempDir(), "stamp");
  std::string flag = absl::StrCat("--stamp=", stamp);
  EXPECT_EQ(RunTool({flag, FileWith("bad.cc", "// Paranoia.\n")}).exit_code, 3);
  EXPECT_FALSE(bedrock::syscalls::stat(stamp).ok());
  EXPECT_EQ(RunTool({flag, FileWith("good.cc", "int a;\n")}).exit_code, 0);
  EXPECT_THAT(bedrock::syscalls::stat(stamp), IsOk());
}

TEST(SourceChecksMainTest, TheExceptionsAreReadFromTheirList) {
  std::string bad = FileWith("bad.cc", "// Paranoia.\n");
  std::string list =
      FileWith("list.txt",
               "# shrink-only: bar-count\n* | why | confession_comments | 1");
  EXPECT_EQ(RunTool({absl::StrCat("--exceptions=", list), bad}).exit_code, 0);

  std::string wrong = FileWith("wrong.txt", "\nbad.cc\n");
  Result result = RunTool({absl::StrCat("--exceptions=", wrong), bad});
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_THAT(result.output,
              HasSubstr(absl::StrCat(wrong, ": line 2 is not `PATH")));
}

}  // namespace
}  // namespace groundrules
