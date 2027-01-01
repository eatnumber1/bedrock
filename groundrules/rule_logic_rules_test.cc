// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The rules of this project as logic: none contradicts others or follows from
// them, and what they say of each line of docs/rules/examples.txt is what the
// line says. `bazel build //:rules_logic` writes all of it as a report.
//
//   rule_logic_rules_test WORDS... RULE...
//
// No proof, and none tried: crux-llvm starts no program, and Z3, a program,
// answers each question. What is claimed of the rules is what Z3 proves of them.

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/flags/parse.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "groundrules/rule_examples.h"
#include "groundrules/rule_load.h"
#include "groundrules/rule_logic.h"
#include "groundrules/rule_solver.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

// chosen: as many as the CPUs that the target asks for. 16 are no faster, and
// what each holds of a scene is then too much for //tools/own_mistakes.
constexpr int kThreads = 8;

// What main() leaves of the arguments.
std::vector<std::string> &Arguments() {
  static absl::NoDestructor<std::vector<std::string>> arguments;
  return *arguments;
}

absl::StatusOr<LoadedRules> Loaded() {
  std::vector<std::string> words;
  std::vector<std::string> files;
  for (const std::string &argument : Arguments()) {
    (absl::EndsWith(argument, ".txt") ? words : files).push_back(argument);
  }
  return LoadRules(words, files);
}

// Each finding as the report has it: an empty list is what the rules must give.
std::vector<std::string> InWords(const std::vector<Finding> &findings) {
  std::vector<std::string> words;
  words.reserve(findings.size());
  for (const Finding &finding : findings) {
    words.push_back(absl::StrCat("where ", finding.scene, ":\n  ",
                                 absl::StrJoin(finding.rules, "\n  ")));
  }
  return words;
}

// What to do about a finding.
constexpr std::string_view kFix =
    "correct one of the rules, or say in the same file what is the exception; "
    "if the rules agree, correct what the word list says of their words, such "
    "as that one of two conditions is `not` the other "
    "(groundrules/README.md, \"The rules as logic\")";

TEST(RuleLogicRulesTest, ContradictNothing) {
  ASSERT_OK_AND_ASSIGN(LoadedRules loaded, Loaded());
  RuleSolver solver(Z3_PATH);
  RuleLogic logic(loaded.rules, loaded.words, solver, kThreads);
  ASSERT_OK_AND_ASSIGN(std::vector<Finding> findings, logic.Contradictions());
  EXPECT_THAT(InWords(findings), testing::IsEmpty()) << kFix;
}

TEST(RuleLogicRulesTest, RepeatNothing) {
  ASSERT_OK_AND_ASSIGN(LoadedRules loaded, Loaded());
  RuleSolver solver(Z3_PATH);
  RuleLogic logic(loaded.rules, loaded.words, solver, kThreads);
  ASSERT_OK_AND_ASSIGN(std::vector<Finding> findings, logic.Redundancies());
  EXPECT_THAT(InWords(findings), testing::IsEmpty()) << kFix;
}

// A sentence that no question reads is one that nothing checks. These are older
// than the test: write a new one in a form that is read (rule_logic.h).
TEST(RuleLogicRulesTest, AreReadButForThree) {
  ASSERT_OK_AND_ASSIGN(LoadedRules loaded, Loaded());
  EXPECT_THAT(loaded.not_read, testing::IsEmpty());
  RuleSolver solver(Z3_PATH);
  RuleLogic logic(loaded.rules, loaded.words, solver, kThreads);
  EXPECT_THAT(logic.NotRead(),
              testing::UnorderedElementsAre(
                  testing::StartsWith("style/bazel-comments: An unusual flag"),
                  testing::StartsWith("style/precedence-abseil-tips: An author "
                                      "may decline"),
                  testing::StartsWith("style/tests-may-crash: An `EXPECT_*`")));
}

TEST(RuleLogicRulesTest, SayOfEachExampleWhatItsLineSays) {
  ASSERT_OK_AND_ASSIGN(LoadedRules loaded, Loaded());
  ASSERT_OK_AND_ASSIGN(std::string text,
                       bedrock::ReadFileToString("docs/rules/examples.txt"));
  ASSERT_OK_AND_ASSIGN(std::vector<NamedExample> examples,
                       ParseExamples(text, loaded.words));
  std::vector<Example> judged;
  judged.reserve(examples.size());
  for (const NamedExample &named : examples) judged.push_back(named.example);

  RuleSolver solver(Z3_PATH);
  RuleLogic logic(loaded.rules, loaded.words, solver, kThreads);
  ASSERT_OK_AND_ASSIGN(std::vector<absl::StatusOr<ExampleResult>> results,
                       logic.JudgeAll(judged));

  std::vector<std::string> unexpected;
  for (size_t i = 0; i < examples.size(); ++i) {
    ASSERT_THAT(results[i], absl_testing::IsOk()) << examples[i].line;
    if (!results[i]->as_expected) unexpected.push_back(examples[i].line);
  }
  EXPECT_THAT(unexpected, testing::IsEmpty());
}

}  // namespace
}  // namespace groundrules

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  ::testing::InitGoogleTest(&argc, argv);
  std::vector<std::string> left;
  for (std::string_view argument : absl::ParseCommandLine(argc, argv)) {
    left.emplace_back(argument);
  }
  groundrules::Arguments().assign(left.begin() + 1, left.end());
  return RUN_ALL_TESTS();
}
