// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The command's exit contract (checks/wrap_binds_main.cc), with the command as
// the program that it reads. No proof, and none tried: it is about a program
// that runs.
#include <sys/wait.h>

#include <string>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::bedrock::TestArgumentPath;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;

constexpr char kTool[] = "checks/wrap_binds";

// The tool's exit status and what it printed.
struct Result {
  int exit_code;
  std::string output;
};

Result RunTool(std::vector<std::string> arguments) {
  arguments.insert(arguments.begin(), kTool);
  absl::StatusOr<bedrock::ProgramRun> run =
      bedrock::RunProgram(kTool, arguments, bedrock::Capture::kOutput);
  if (!run.ok()) return {.exit_code = -1, .output = run.status().ToString()};
  return {.exit_code = WEXITSTATUS(run->wait_status), .output = run->output};
}

std::string Nm() { return TestArgumentPath("nm"); }

TEST(WrapBindsMainTest, AnAcceptedProgramExitsZeroAndMakesTheFile) {
  std::string out = absl::StrCat(::testing::TempDir(), "out");
  Result result = RunTool({Nm(), out, "//a:b", "cc_test", "counted", kTool});
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_THAT(result.output, IsEmpty());
  EXPECT_THAT(bedrock::ReadFileToString(out), IsOkAndHolds(""));

  result =
      RunTool({Nm(), "/no/such/out", "//a:b", "cc_test", "counted", kTool});
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_THAT(result.output, HasSubstr("/no/such/out"));
}

TEST(WrapBindsMainTest, ARefusedProgramExitsThree) {
  Result result = RunTool(
      {Nm(), "", "//a:b", "cc_test", "counted", kTool, "-Wl,--wrap=main"});
  EXPECT_EQ(result.exit_code, 3);
  EXPECT_THAT(result.output,
              HasSubstr("//a:b: --wrap=main has no defined __wrap_main"));
  EXPECT_THAT(result.output, HasSubstr("was made by \"cc_test\""));

  result = RunTool(
      {Nm(), "", "//a:b", "cc_test", "uncounted", kTool, "-Wl,--wrap=main"});
  EXPECT_EQ(result.exit_code, 3);
  EXPECT_THAT(result.output, HasSubstr("no defined __wrap_main"));
  EXPECT_THAT(result.output, Not(HasSubstr("was made by")));
}

TEST(WrapBindsMainTest, NoVerdictExitsTwo) {
  Result result =
      RunTool({Nm(), "", "//a:b", "cc_test", "counted", "no/such/program"});
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_THAT(result.output, HasSubstr("no/such/program"));

  result = RunTool({});
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_THAT(result.output, HasSubstr("usage: "));
}

}  // namespace
}  // namespace groundrules
