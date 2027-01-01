// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The command's exit contract (groundrules/rule_logic_main.cc), run with files
// of its own.
//
// No proof, and none tried: crux-llvm starts no program.
#include <sys/types.h>
#include <sys/wait.h>

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::AnyOf;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

constexpr char kTool[] = "groundrules/rule_logic_report";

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

std::string InTemp(std::string_view name) {
  return absl::StrCat(::testing::TempDir(), name);
}
// A rule file, below a docs/rules of the test's own.
std::string RuleFile(std::string_view name) {
  return InTemp(absl::StrCat("docs/rules/process/", name, ".md"));
}

class RuleLogicMainTest : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    for (std::string_view below : {"docs", "docs/rules", "docs/rules/process"}) {
      constexpr mode_t kMode = 0755;
      // Another suite of this process may have made it.
      EXPECT_THAT(bedrock::syscalls::mkdir(InTemp(below), kMode),
                  AnyOf(IsOk(), StatusIs(absl::StatusCode::kAlreadyExists)));
    }
  }

  void SetUp() override {
    Write(InTemp("words.txt"),
          "term agent\nterm reviewer : agent\nterm branch\nterm test\n"
          "verb delete deletes\nverb push pushes\nverb run runs\n");
    Write(InTemp("examples.txt"),
          "allowed | An agent deletes a branch. |\n"
          "allowed | An agent runs a test. |\n");
    Write(RuleFile("ban"), "---\n---\n\nAn agent must not delete a branch.\n");
    Write(RuleFile("duty"), "---\n---\n\nAn agent must delete a branch.\n");
    Write(RuleFile("unread"),
          "---\n---\n\nAn agent must frob a branch.\n"
          "An agent or a reviewer must run a test.\n");
  }

  static void Write(const std::string &path, std::string_view text) {
    ASSERT_THAT(bedrock::WriteStringToFile(path, text), IsOk());
  }
};

// A report with findings is still made: what fails for them is another test.
TEST_F(RuleLogicMainTest, WritesTheReportAndExitsWithZeroWhateverItSays) {
  Result result =
      RunTool({absl::StrCat("--z3=", Z3_PATH),
               absl::StrCat("--examples=", InTemp("examples.txt")),
               absl::StrCat("--output=", InTemp("report.txt")),
               InTemp("words.txt"), RuleFile("ban"), RuleFile("duty"),
               RuleFile("unread")});

  EXPECT_EQ(result.exit_code, 0);
  EXPECT_THAT(result.output, IsEmpty());
  ASSERT_OK_AND_ASSIGN(std::string report,
                       bedrock::ReadFileToString(InTemp("report.txt")));
  EXPECT_THAT(report, HasSubstr("sentences read: 3, not read: 2, "
                                "contradictions: 1,"));
  EXPECT_THAT(report, HasSubstr("allowed | An agent deletes a branch. |\n"
                                "  the rules say: nothing, for they "
                                "contradict each other\n"));
  EXPECT_THAT(report, HasSubstr("process/unread: An agent must frob a branch."));
  // The sentence that the parser reads and the questions do not.
  EXPECT_THAT(report,
              HasSubstr("process/unread: An agent or a reviewer must run"));
}

// What stands in for `%` in the arguments of a case is the test's directory.
struct Failure {
  std::string_view name;
  std::vector<std::string_view> arguments;
  std::string_view message;
};

class RuleLogicMainFailureTest
    : public RuleLogicMainTest,
      public ::testing::WithParamInterface<Failure> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RuleLogicMainFailureTest, ExitsWithTwoAndSaysWhy) {
  Write(InTemp("bad_examples.txt"), "no example\n");
  std::vector<std::string> arguments;
  for (std::string_view given : GetParam().arguments) {
    std::string argument;
    for (char c : given) {
      if (c == '%') {
        argument += ::testing::TempDir();
      } else {
        argument += c;
      }
    }
    arguments.push_back(argument);
  }

  Result result = RunTool(arguments);

  EXPECT_EQ(result.exit_code, 2);
  EXPECT_THAT(result.output, HasSubstr(GetParam().message));
}

constexpr std::string_view kZ3 = "--z3=" Z3_PATH;
// Answers nothing, which is refused as any failure of Z3 is.
constexpr std::string_view kBrokenZ3 = "--z3=" FAKE_Z3_PATH;
constexpr std::string_view kExamples = "--examples=%examples.txt";
constexpr std::string_view kOutput = "--output=%unused.txt";
constexpr std::string_view kWords = "%words.txt";
constexpr std::string_view kBan = "%docs/rules/process/ban.md";
constexpr std::string_view kDuty = "%docs/rules/process/duty.md";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, RuleLogicMainFailureTest,
    ::testing::Values(
        Failure{"NoZ3", {kExamples, kOutput, kWords}, "usage:"},
        Failure{"NoExamples", {kZ3, kOutput, kWords}, "usage:"},
        Failure{"NoOutput", {kZ3, kExamples, kWords}, "usage:"},
        Failure{"NoWordList",
                {kZ3, kExamples, kOutput, kBan},
                "the word lists come first"},
        Failure{"NoArguments",
                {kZ3, kExamples, kOutput},
                "the word lists come first"},
        Failure{"AMissingRuleFile",
                {kZ3, kExamples, kOutput, kWords, "%none.md"},
                "none.md"},
        Failure{"MissingExamples",
                {kZ3, "--examples=%none.txt", kOutput, kWords},
                "none.txt"},
        Failure{"BadExamples",
                {kZ3, "--examples=%bad_examples.txt", kOutput, kWords},
                "bad_examples.txt: line 1"},
        // A duty and its ban are asked about for a contradiction, a ban alone
        // only for what it follows from, and no rule only for the examples.
        Failure{"NoAnswerOnContradictions",
                {kBrokenZ3, kExamples, kOutput, kWords, kBan, kDuty},
                "Z3 says:"},
        Failure{"NoAnswerOnRedundancies",
                {kBrokenZ3, kExamples, kOutput, kWords, kBan},
                "Z3 says:"},
        Failure{"NoAnswerOnAnExample",
                {kBrokenZ3, kExamples, kOutput, kWords},
                "An agent deletes a branch. |: "},
        Failure{"AnOutputThatCannotBeWritten",
                {kZ3, kExamples, "--output=%none/report.txt", kWords},
                "none/report.txt"}),
    bedrock::CaseName());

}  // namespace
}  // namespace groundrules
