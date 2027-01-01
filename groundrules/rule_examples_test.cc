// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the parser is made of absl::StrSplit and
// std::string, which crux-llvm cannot run. The real examples are read by
// //groundrules:rule_logic_rules_test.
#include "groundrules/rule_examples.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "groundrules/rule_language.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::StatusIs;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::SizeIs;

constexpr std::string_view kWords = R"(
term agent
term branch
term foreign branch : branch
term credential
term service
verb delete deletes
verb print prints
verb send sends
verb sign signs
verb weaken weakens
)";

absl::StatusOr<WordList> Words() { return WordList::Parse(kWords); }

TEST(RuleExamplesTest, ReadsVerdictClausesAndRuleOfEachLine) {
  ASSERT_OK_AND_ASSIGN(WordList words, Words());
  constexpr std::string_view kText =
      "# A comment, then a blank line.\n"
      "\n"
      "forbidden | An agent deletes a foreign branch. | process/worktrees\n"
      "allowed | An agent sends a credential. |\n"
      "required | An agent signs a credential. An agent prints a credential. "
      "| process/keys-stay-on-this-machine\n";
  ASSERT_OK_AND_ASSIGN(std::vector<NamedExample> examples,
                       ParseExamples(kText, words));

  ASSERT_THAT(examples, SizeIs(3));
  EXPECT_EQ(examples[0].line,
            "forbidden | An agent deletes a foreign branch. | "
            "process/worktrees");
  EXPECT_EQ(examples[0].example.verdict, Verdict::kForbidden);
  EXPECT_THAT(examples[0].example.clauses, SizeIs(1));
  EXPECT_EQ(examples[0].example.rule, "process/worktrees");

  EXPECT_EQ(examples[1].example.verdict, Verdict::kAllowed);
  EXPECT_THAT(examples[1].example.clauses, SizeIs(1));
  EXPECT_THAT(examples[1].example.rule, IsEmpty());

  EXPECT_EQ(examples[2].example.verdict, Verdict::kRequired);
  EXPECT_THAT(examples[2].example.clauses, SizeIs(2));
  EXPECT_EQ(examples[2].example.rule, "process/keys-stay-on-this-machine");
}

// Each line here is wrong in one way, and the error must name the second line,
// where it is.
TEST(RuleExamplesTest, ErrorNamesTheLineThatIsWrong) {
  ASSERT_OK_AND_ASSIGN(WordList words, Words());
  std::vector<std::string_view> wrong_lines = {
      // Too few or too many fields.
      "forbidden | An agent deletes a foreign branch.",
      "forbidden | An agent deletes a foreign branch. | a | b",
      // A verdict that is not one of the three.
      "banned | An agent deletes a foreign branch. | process/worktrees",
      // A clause with no full stop, and a clause with a word that is not in
      // the word list.
      "forbidden | An agent deletes a foreign branch | process/worktrees",
      "forbidden | An agent deletes a foreign tree. | process/worktrees",
      // No clause at all.
      "forbidden |  | process/worktrees",
  };
  for (std::string_view wrong : wrong_lines) {
    std::string text =
        absl::StrCat("allowed | An agent sends a credential. |\n", wrong, "\n");
    absl::StatusOr<std::vector<NamedExample>> examples =
        ParseExamples(text, words);
    EXPECT_THAT(examples, StatusIs(absl::StatusCode::kInvalidArgument))
        << wrong;
    if (!examples.ok()) {
      EXPECT_THAT(examples.status().ToString(), HasSubstr("line 2: ")) << wrong;
    }
  }
}

// A check with no input must refuse, not pass.
TEST(RuleExamplesTest, TextWithNoExampleIsAnError) {
  ASSERT_OK_AND_ASSIGN(WordList words, Words());
  EXPECT_THAT(ParseExamples("", words),
              StatusIs(absl::StatusCode::kInvalidArgument));
  EXPECT_THAT(ParseExamples("# Only a comment.\n\n", words),
              StatusIs(absl::StatusCode::kInvalidArgument));
}

}  // namespace
}  // namespace groundrules
