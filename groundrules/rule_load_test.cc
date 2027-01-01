// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: what is loaded is files and std::string, whose code
// crux-llvm cannot run.
#include "groundrules/rule_load.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "groundrules/rule_logic.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

constexpr std::string_view kWords =
    "term agent\nterm branch\nverb delete deletes\nverb push pushes\n";

// A rule file with the front matter `keys` and the text `body`.
std::string RuleText(std::string_view keys, std::string_view body) {
  std::string text = "---\n";
  text.append(keys).append("---\n\n").append(body);
  return text;
}

// Each test starts in a directory of its own with docs/rules/process/ in it,
// so that it names files as a project does.
class RuleLoadTest : public testing::Test {
 protected:
  void SetUp() override {
    const auto *info = testing::UnitTest::GetInstance()->current_test_info();
    // The name of a case of a TEST_P has a `/`.
    std::string name = info->name();
    for (char &c : name) {
      if (c == '/') c = '_';
    }
    std::string directory = testing::TempDir() + name;
    constexpr mode_t kMode = 0755;
    for (std::string_view below :
         {"", "/docs", "/docs/rules", "/docs/rules/process",
          "/olddocs", "/olddocs/rules"}) {
      ASSERT_THAT(bedrock::syscalls::mkdir(directory + std::string(below), kMode),
                  IsOk());
    }
    ASSERT_THAT(bedrock::syscalls::chdir(directory), IsOk());
    Write("words.txt", kWords);
  }

  static void Write(std::string_view path, std::string_view text) {
    ASSERT_THAT(bedrock::WriteStringToFile(path, text), IsOk());
  }
};

auto Rule(std::string_view id, const std::vector<std::string> &exception_to) {
  return AllOf(Field(&LogicRule::id, id),
               Field(&LogicRule::exception_to, exception_to));
}

// `exception_to` names ids, which become the files that have them. A name that
// no file read here has is no exception, and neither is a file without an id.
TEST_F(RuleLoadTest, NamesEachRuleByItsFileAndItsExceptionsToo) {
  Write("docs/rules/process/base.md",
        RuleText("id: rule-base\n", "An agent must not delete a branch.\n"));
  Write("docs/rules/process/other.md",
        RuleText("id: rule-other\nexception_to: [rule-base, rule-elsewhere]\n",
                 "An agent may delete a branch.\n"));
  Write("docs/rules/process/unnamed.md",
        RuleText("", "An agent may push a branch.\n"));
  // A rule of a source is read where that source is.
  Write("docs/rules/process/shared.md",
        RuleText("source: groundrules\n", "An agent must push a branch.\n"));

  ASSERT_OK_AND_ASSIGN(
      LoadedRules loaded,
      LoadRules({"words.txt"},
                {"docs/rules/process/base.md", "docs/rules/process/other.md",
                 "docs/rules/process/unnamed.md",
                 "docs/rules/process/shared.md"}));

  EXPECT_THAT(loaded.rules,
              ElementsAre(Rule("process/base", {}),
                          Rule("process/other", {"process/base"}),
                          Rule("process/unnamed", {})));
  EXPECT_THAT(loaded.not_read, IsEmpty());
}

TEST_F(RuleLoadTest, ListsASentenceThatCannotBeReadAndReadsTheRest) {
  Write("docs/rules/process/base.md",
        RuleText("",
                 "An agent must frob a branch.\nAn agent may push a branch.\n"));

  ASSERT_OK_AND_ASSIGN(
      LoadedRules loaded,
      LoadRules({"words.txt"}, {"docs/rules/process/base.md"}));

  EXPECT_THAT(loaded.rules, ElementsAre(Rule("process/base", {})));
  EXPECT_THAT(loaded.not_read,
              ElementsAre(AllOf(
                  HasSubstr("process/base: An agent must frob a branch. ("),
                  HasSubstr("has 'frob' where a verb of the word list"))));
}

struct Unloadable {
  std::string_view name;
  std::string_view words;  // the path of the word list
  std::string_view rule;   // the path of the rule file
  std::string_view text;   // of the rule file, if it is written
  absl::StatusCode code;
  std::string_view message;
};

class RuleLoadRefusalTest : public RuleLoadTest,
                            public testing::WithParamInterface<Unloadable> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RuleLoadRefusalTest, IsAnError) {
  const Unloadable &given = GetParam();
  Write("bad_words.txt", "noun agent\n");
  if (!given.text.empty()) Write(given.rule, given.text);

  EXPECT_THAT(LoadRules({std::string(given.words)}, {std::string(given.rule)}),
              StatusIs(given.code, HasSubstr(given.message)));
}

constexpr std::string_view kGood = "---\n---\n\nAn agent may push a branch.\n";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, RuleLoadRefusalTest,
    testing::Values(
        Unloadable{"NoWordList", "none.txt", "docs/rules/process/a.md", kGood,
                   absl::StatusCode::kNotFound, "none.txt"},
        Unloadable{"ABadWordList", "bad_words.txt", "docs/rules/process/a.md",
                   kGood, absl::StatusCode::kInvalidArgument,
                   "bad_words.txt line 1"},
        Unloadable{"NoRuleFile", "words.txt", "docs/rules/process/none.md", "",
                   absl::StatusCode::kNotFound, "none.md"},
        Unloadable{"NoFrontMatter", "words.txt", "docs/rules/process/a.md",
                   "An agent may push a branch.\n",
                   absl::StatusCode::kInvalidArgument,
                   "docs/rules/process/a.md: has no front matter"},
        Unloadable{"ARuleOutsideTheRules", "words.txt", "a.md", kGood,
                   absl::StatusCode::kInvalidArgument,
                   "a rule file is below docs/rules/"},
        Unloadable{"ADirectoryThatOnlyEndsAlike", "words.txt",
                   "olddocs/rules/a.md", kGood,
                   absl::StatusCode::kInvalidArgument,
                   "a rule file is below docs/rules/"}),
    bedrock::CaseName());

}  // namespace
}  // namespace groundrules
