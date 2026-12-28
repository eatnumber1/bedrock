// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The command's exit contract (groundrules/rule_check_main.cc), run with
// files of its own.
#include <sys/wait.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOk;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

constexpr char kTool[] = "groundrules/rule_check";
std::string Words() { return absl::StrCat(::testing::TempDir(), "words.txt"); }
std::string Rule() { return absl::StrCat(::testing::TempDir(), "rule.md"); }
std::string MissingWords() {
  return absl::StrCat(::testing::TempDir(), "no-such-file.txt");
}
std::string MissingRule() {
  return absl::StrCat(::testing::TempDir(), "no-such-file.md");
}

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

class RuleCheckMainTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_THAT(
        bedrock::WriteStringToFile(Words(), "term code\nverb run runs\n"),
        IsOk());
    ASSERT_THAT(WriteRule("Code must run."), IsOk());
  }

  static absl::Status WriteRule(std::string_view text) {
    return bedrock::WriteStringToFile(
        Rule(), absl::StrCat("---\nid: rule-a\n---\n\n", text));
  }
};

TEST_F(RuleCheckMainTest, AcceptedRulesExitZeroAndPrintNothing) {
  Result result = RunTool({Words(), Rule()});
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_THAT(result.output, IsEmpty());
}

TEST_F(RuleCheckMainTest, ARefusedRuleExitsThreeWithItsRefusal) {
  ASSERT_THAT(WriteRule("Code must nuke."), IsOk());
  Result result = RunTool({Words(), Rule()});
  EXPECT_EQ(result.exit_code, 3);
  EXPECT_THAT(result.output, HasSubstr("has 'nuke' where"));
}

TEST_F(RuleCheckMainTest, AFileThatCannotBeReadExitsTwo) {
  Result words = RunTool({MissingWords(), Rule()});
  EXPECT_EQ(words.exit_code, 2);
  EXPECT_THAT(words.output, HasSubstr(MissingWords()));
  Result rule = RunTool({Words(), MissingRule()});
  EXPECT_EQ(rule.exit_code, 2);
  EXPECT_THAT(rule.output, HasSubstr(MissingRule()));
}

TEST_F(RuleCheckMainTest, AWordListThatIsRefusedExitsTwo) {
  ASSERT_THAT(bedrock::WriteStringToFile(Words(), "noun code\n"), IsOk());
  Result result = RunTool({Words(), Rule()});
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_THAT(result.output, HasSubstr("line 1: is none of"));
}

TEST_F(RuleCheckMainTest, AProjectAddsAWordListOfItsOwn) {
  const std::string own_words = absl::StrCat(::testing::TempDir(), "own.txt");
  ASSERT_THAT(bedrock::WriteStringToFile(own_words, "verb nuke nukes\n"),
              IsOk());
  ASSERT_THAT(WriteRule("Code must nuke."), IsOk());
  Result result = RunTool({Words(), own_words, Rule()});
  EXPECT_EQ(result.exit_code, 0);
  EXPECT_THAT(result.output, IsEmpty());
}

TEST_F(RuleCheckMainTest, AnErrorInAWordListNamesItsFileAndLine) {
  const std::string own_words = absl::StrCat(::testing::TempDir(), "again.txt");
  ASSERT_THAT(bedrock::WriteStringToFile(own_words, "\nterm code\n"), IsOk());
  Result result = RunTool({Words(), own_words, Rule()});
  EXPECT_EQ(result.exit_code, 2);
  EXPECT_THAT(result.output,
              HasSubstr(absl::StrCat(own_words, " line 2: 'code' is listed")));
}

TEST_F(RuleCheckMainTest, DoesNotReadASharedRuleThatTheProjectLeavesOut) {
  // One file that is refused, as a shared rule and as one of the project.
  const std::string home = absl::StrCat(::testing::TempDir(), "/home/");
  const std::string own = "docs/rules/style/a.md";
  const std::string shared = absl::StrCat(home, own);
  std::error_code error;
  for (const std::string &path : {own, shared}) {
    std::filesystem::create_directories(
        std::filesystem::path(path).parent_path(), error);
    ASSERT_FALSE(error);
    ASSERT_THAT(bedrock::WriteStringToFile(
                    path, "---\nid: rule-b\n---\n\nCode must nuke."),
                IsOk());
  }
  const std::string left_out = absl::StrCat(::testing::TempDir(), "left_out");
  ASSERT_THAT(bedrock::WriteStringToFile(left_out, "style/a: Why.\n"), IsOk());
  const std::string without = absl::StrCat("--without=", left_out);

  EXPECT_EQ(RunTool({Words(), Rule(), shared}).exit_code, 3);
  EXPECT_EQ(RunTool({without, Words(), Rule(), shared}).exit_code, 0);
  EXPECT_EQ(RunTool({without, Words(), Rule(), own}).exit_code, 3);
  EXPECT_EQ(
      RunTool({absl::StrCat("--without=", MissingRule()), Words(), Rule()})
          .exit_code,
      2);
}

TEST_F(RuleCheckMainTest, NoWordListOrNoRuleExitsTwoWithTheUsage) {
  for (const std::vector<std::string> &arguments :
       {std::vector<std::string>{}, {Words()}, {Rule()}}) {
    Result result = RunTool(arguments);
    EXPECT_EQ(result.exit_code, 2);
    EXPECT_THAT(result.output, HasSubstr("usage: rule_check WORDS... FILE..."));
  }
}

}  // namespace
}  // namespace groundrules
