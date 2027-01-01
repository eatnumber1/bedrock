// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: each claim is of what the parser makes of a
// sentence, which is std::string code that crux-llvm cannot run.
#include "groundrules/rule_form.h"

#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "groundrules/rule_language.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::SizeIs;

constexpr std::string_view kWords = R"(
term agent
term gate
term proof
term reviewer
term test
term tool

verb fail fails
verb have has
verb lack lacks : not have
verb run runs

state atomic
state durable
)";

struct Refused {
  std::string name;
  std::string sentence;
  std::string why;
};

class RefusedRuleTest : public testing::TestWithParam<Refused> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RefusedRuleTest, SaysWhyNoQuestionReadsIt) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kWords));
  ASSERT_OK_AND_ASSIGN(RuleSentence sentence,
                       ParseRuleSentence(GetParam().sentence, words));
  EXPECT_THAT(FormOfRule(sentence, words),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr(GetParam().why)));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    FormTest, RefusedRuleTest,
    testing::Values(
        Refused{"ANegatingVerbBesideAnother",
                "An agent must lack or run a test.",
                "beside one that does not"},
        Refused{"EitherObjectOfANegatingVerb",
                "An agent must lack a test or a proof.", "`or` joins"},
        Refused{"APermissionToLack", "An agent may lack a test.",
                "a permission not to do a thing"},
        Refused{"OnlyWhoMayLack", "Only an agent may lack a test.",
                "a permission not to do a thing"},
        Refused{"TwoObjectsOfACondition",
                "When a gate runs a test and a proof, an agent must run a "
                "tool.",
                "`and` joins the objects of its condition"},
        Refused{"AConditionThatDeniesTwice",
                "When a gate does not run no test, an agent must run a tool.",
                "denies twice"},
        Refused{"AConditionWithTwoDeniedNouns",
                "When no gate runs no test, an agent must run a tool.",
                "denies twice"},
        Refused{"AConditionThatDeniesANegatingVerb",
                "When no gate lacks a test, an agent must run a tool.",
                "denies twice"},
        Refused{"EitherState", "A test must be durable or atomic.",
                "`or` joins more than objects"},
        Refused{"EitherStateOfACondition",
                "When a test is durable or atomic, an agent must run a tool.",
                "`or` joins more than objects"},
        Refused{"EitherKindOfACondition",
                "When a tool is a gate or a proof, an agent must run a test.",
                "of one thing that it is of two kinds"},
        Refused{"TwoObjectsThatAConditionDenies",
                "When a gate does not run a test or a proof, an agent must run "
                "a tool.",
                "denies more than one thing"},
        Refused{"AConditionWithOnly",
                "When only a gate runs a test, an agent must run a tool.",
                "`only` stands before the subject"},
        Refused{"AStateOrANounOfACondition",
                "When a test is durable or a proof, an agent must run a tool.",
                "`or` joins more than objects"},
        Refused{"EitherStateOfAThatClause",
                "An agent must run a test that is durable or atomic.",
                "`or` joins more than objects"},
        Refused{"EitherStateOfAClauseAfterBefore",
                "An agent must run a tool before a test is durable or atomic.",
                "`or` joins more than objects"},
        Refused{"OneOfSeveralSubjects",
                "An agent or a reviewer must run a test.",
                "one of several subjects"}),
    bedrock::CaseName());

class RefusedDefinitionTest : public testing::TestWithParam<Refused> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RefusedDefinitionTest, IsNoDefinitionUnlessItIsAIsB) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kWords));
  ASSERT_OK_AND_ASSIGN(RuleSentence sentence,
                       ParseRuleSentence(GetParam().sentence, words));
  EXPECT_THAT(FormOfDefinition(sentence),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr(GetParam().why)));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    FormTest, RefusedDefinitionTest,
    testing::Values(
        Refused{"WithACondition", "When a gate fails, a proof is a test.",
                "not `A is B`"},
        Refused{"OfTwoThings", "A proof and a gate is a test.", "not `A is B`"},
        Refused{"OfTwoKinds", "A proof is a test and a gate.", "not `A is B`"},
        Refused{"WithAPhrase", "A proof is a test in a gate.", "not `A is B`"},
        Refused{"WithAState", "A proof is a test durable.", "not `A is B`"}),
    bedrock::CaseName());

struct Lacks {
  std::string name;
  std::string sentence;
  RuleModal modal;
};

class NegatingVerbTest : public testing::TestWithParam<Lacks> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(NegatingVerbTest, IsReadAsTheOtherVerbTheOtherWayRound) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kWords));
  ASSERT_OK_AND_ASSIGN(RuleSentence sentence,
                       ParseRuleSentence(GetParam().sentence, words));
  ASSERT_OK_AND_ASSIGN(RuleForm form, FormOfRule(sentence, words));
  EXPECT_EQ(form.modal, GetParam().modal);
  EXPECT_THAT(form.verbs, ElementsAre("have"));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    FormTest, NegatingVerbTest,
    testing::Values(
        Lacks{"Must", "An agent must lack a test.", RuleModal::kMustNot},
        Lacks{"MustNot", "An agent must not lack a test.", RuleModal::kMust},
        Lacks{"Should", "An agent should lack a test.", RuleModal::kShouldNot},
        Lacks{"ShouldNot", "An agent should not lack a test.",
              RuleModal::kShould}),
    bedrock::CaseName());

struct Read {
  std::string name;
  std::string sentence;
  int readings;
  bool ban;
};

class ReadRuleTest : public testing::TestWithParam<Read> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(ReadRuleTest, HasItsReadingsAndSaysWhetherItBans) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kWords));
  ASSERT_OK_AND_ASSIGN(RuleSentence sentence,
                       ParseRuleSentence(GetParam().sentence, words));
  ASSERT_OK_AND_ASSIGN(RuleForm form, FormOfRule(sentence, words));
  EXPECT_THAT(form.readings, SizeIs(GetParam().readings));
  EXPECT_EQ(form.IsBan(), GetParam().ban);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    FormTest, ReadRuleTest,
    testing::Values(
        Read{"ABanWithEither",
             "An agent must not run a tool with a test or a proof.", 2, true},
        Read{"ABanWithBoth",
             "An agent must not run a tool with a test and a proof.", 1, true},
        Read{"ABanWithOne", "An agent must not run a tool with a test.", 1,
             true},
        Read{"ADutyInsteadOfAnObject",
             "An agent must run a proof instead of a test.", 1, true},
        Read{"APermissionInsteadOfAnObject",
             "An agent may run a proof instead of a test.", 1, false},
        Read{"ADutyInsteadOfWithNoObject",
             "An agent must fail instead of a test.", 1, false},
        Read{"OneOfSeveralThatMustNot",
             "An agent or a reviewer must not run a tool.", 1, true},
        Read{"OneOfSeveralThatShouldNot",
             "An agent or a reviewer should not run a tool.", 1, true},
        Read{"OnlyOneOfSeveral",
             "Only an agent or a reviewer may run a tool.", 1, true}),
    bedrock::CaseName());

}  // namespace
}  // namespace groundrules
