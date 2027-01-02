// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the parser and the word list are made of
// std::string, whose code crux-llvm cannot run.
#include "groundrules/rule_language.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::SizeIs;

constexpr std::string_view kWords = R"(
# Whom a rule binds.
term agent
term author : agent
term reviewer : agent
term cloud thread : agent
term reader

term baseline
term Bazel
term branch
term main : branch
term checkout
term class
term code
term change
term evidence
term kernel value
term KVM
term machine
term one-off run
term package
term software
term Bazel server
term credential
term crash
term commit
term debug string : string
term failure
term gate
term string
term test
term large test
term timer
term timeout : timer
term time bound
term tool

verb contain contains
verb create creates
verb depend depends
verb fail fails
verb delete deletes
verb have has
verb quote quotes
verb remove removes
verb ship ships
verb stop stops
verb fix fixes
verb land lands
verb log logs
verb lower lowers
verb print prints
verb push pushes
verb run runs
verb send sends
verb test tests
verb use uses
verb write writes

state durable
state first

say checkout : clone
say checkout : worktree
)";

absl::StatusOr<WordList> Words() { return WordList::Parse(kWords); }

absl::StatusOr<RuleSentence> Read(std::string_view text) {
  ASSIGN_OR_RETURN(WordList words, Words());
  return ParseRuleSentence(text, words);
}

auto Refused(std::string_view message) {
  return StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr(message));
}

auto Term(std::string_view term) { return Field(&RuleNoun::term, term); }

auto Noun(std::string_view term, std::string_view qualifier) {
  return AllOf(Term(term), Field(&RuleNoun::qualifier, qualifier),
               Field(&RuleNoun::every, false));
}

absl::StatusOr<RuleRelation> Relation(std::string_view first,
                                      std::string_view second) {
  ASSIGN_OR_RETURN(WordList words, Words());
  ASSIGN_OR_RETURN(RuleSentence one, ParseRuleSentence(first, words));
  ASSIGN_OR_RETURN(RuleSentence other, ParseRuleSentence(second, words));
  return CompareRules(one, other, words);
}

TEST(WordListTest, AcceptsAnEmptyList) {
  EXPECT_THAT(WordList::Parse(""), IsOk());
}

TEST(WordListTest, ATermIsAKindOfItsBroaderTermsAndOfTheTermItEndsWith) {
  ASSERT_OK_AND_ASSIGN(WordList words, Words());
  EXPECT_TRUE(words.IsKindOf("timeout", "timer"));
  EXPECT_TRUE(words.IsKindOf("large test", "test"));
  EXPECT_TRUE(words.IsKindOf("`Backing` class", "class"));
  EXPECT_TRUE(words.IsKindOf("test", "test"));
  EXPECT_FALSE(words.IsKindOf("timer", "timeout"));
  EXPECT_FALSE(words.IsKindOf("test", "large test"));
}

TEST(WordListTest, RefusesALineItCannotRead) {
  EXPECT_THAT(WordList::Parse("\nnoun agent"), Refused("line 2: is none of"));
  EXPECT_THAT(WordList::Parse("term"), Refused("line 1: names no word"));
  EXPECT_THAT(WordList::Parse("verb run"), Refused("line 1: is none of"));
  EXPECT_THAT(WordList::Parse("state very durable"),
              Refused("line 1: is none of"));
  EXPECT_THAT(WordList::Parse("say checkout"), Refused("line 1: is none of"));
}

TEST(WordListTest, RefusesAWordWithTwoMeanings) {
  EXPECT_THAT(WordList::Parse("term agent\nterm agent"),
              Refused("line 2: 'agent' is listed twice"));
  EXPECT_THAT(WordList::Parse("term agent that runs"),
              Refused("line 1: 'that' belongs to the grammar"));
  EXPECT_THAT(WordList::Parse("term clone\nsay checkout : clone"),
              Refused("'clone' is both a word to use and one to replace"));
  EXPECT_THAT(WordList::Parse("verb clone clones\nsay create : clone"),
              Refused("'clone' is both a word to use and one to replace"));
  EXPECT_THAT(WordList::Parse("state stable\nsay durable : stable"),
              Refused("'stable' is both a word to use and one to replace"));
  EXPECT_THAT(WordList::Parse("say checkout : clone\nsay copy : clone"),
              Refused("line 2: 'say copy : clone' says again"));
}

TEST(WordListTest, RefusesAVerbOrAStateListedTwice) {
  EXPECT_THAT(WordList::Parse("verb run runs\nverb run ran"),
              Refused("line 2: 'verb run ran' says again"));
  EXPECT_THAT(WordList::Parse("state durable\nstate durable"),
              Refused("line 2: 'state durable' says again"));
}

TEST(WordListTest, RefusesABroaderTermThatIsNotListed) {
  EXPECT_THAT(WordList::Parse("term timeout : timer"),
              Refused("'timer', a kind of which is 'timeout', is no "
                      "term of the list"));
}

TEST(ParseRuleSentenceTest, ReadsWhoMustNotDoWhatToWhat) {
  ASSERT_OK_AND_ASSIGN(
      RuleSentence rule,
      Read("An agent must not print, log or send a credential."));
  EXPECT_EQ(rule.modal, RuleModal::kMustNot);
  EXPECT_THAT(rule.subjects, ElementsAre(Term("agent")));
  EXPECT_THAT(rule.verbs, ElementsAre("print", "log", "send"));
  EXPECT_THAT(rule.objects, ElementsAre(Term("credential")));
  EXPECT_THAT(rule.phrases, IsEmpty());
  EXPECT_THAT(rule.condition, IsEmpty());
}

TEST(ParseRuleSentenceTest, ReadsAConditionUpToItsComma) {
  ASSERT_OK_AND_ASSIGN(RuleSentence rule,
                       Read("When a test fails in a gate, the author must "
                            "first fix the test."));
  EXPECT_EQ(rule.condition, "when a test fails in a gate");
  EXPECT_THAT(rule.subjects, ElementsAre(Term("author")));
  EXPECT_THAT(rule.states, ElementsAre("first"));
  EXPECT_THAT(rule.verbs, ElementsAre("fix"));
}

TEST(ParseRuleSentenceTest, GivesAPhraseToTheVerbAndOfAndThatToTheNoun) {
  ASSERT_OK_AND_ASSIGN(RuleSentence rule,
                       Read("Code must not use the string of a test instead "
                            "of a `Status`."));
  EXPECT_THAT(rule.objects, ElementsAre(Noun("string", "of a test")));
  EXPECT_THAT(rule.phrases,
              ElementsAre(Field(&RulePhrase::text, "instead of a `Status`")));
}

TEST(ParseRuleSentenceTest, GivesAPhraseAfterAThatClauseToTheVerbOfTheClause) {
  ASSERT_OK_AND_ASSIGN(RuleSentence rule,
                       Read("An author must fix a test that fails in a gate."));
  EXPECT_THAT(rule.objects, ElementsAre(Noun("test", "that fails in a gate")));
  EXPECT_THAT(rule.phrases, IsEmpty());
}

TEST(ParseRuleSentenceTest, GivesAPhraseBeforeTheVerbToTheSubject) {
  ASSERT_OK_AND_ASSIGN(RuleSentence rule,
                       Read("Code in a test may use a timer."));
  EXPECT_THAT(rule.subjects, ElementsAre(Noun("code", "in a test")));
}

TEST(ParseRuleSentenceTest, ReadsAChoiceOfStates) {
  ASSERT_OK_AND_ASSIGN(
      RuleSentence rule,
      Read("A string must be durable, first or durable in a test."));
  EXPECT_THAT(rule.states, ElementsAre("durable", "first", "durable"));
  EXPECT_THAT(Read("A string must be durable or a test."),
              Refused("has 'or' where"));
}

TEST(ParseRuleSentenceTest, RefusesAListWithTwoReadings) {
  EXPECT_THAT(Read("Code must use a test, a tool and a timer or a string."),
              Refused("has 'or' where"));
  EXPECT_THAT(Read("Code must use a test or a tool and a timer."),
              Refused("has 'and' where"));
  EXPECT_THAT(Read("Code must use a test, a tool."),
              Refused("ends where 'and' or 'or'"));
}

TEST(ParseRuleSentenceTest, ReadsEachShape) {
  for (std::string_view text :
       {"Only a reviewer may push main.", "Bazel must run a test.",
        "Code should not use a timer.", "An author should fix a failure.",
        "A timeout is not a time bound.",
        "After a failure, the gate must not push main.",
        "Before an agent pushes a branch, the agent must run each test.",
        "A test must print whether the tool runs.",
        "The author must run the test after the author fixes the failure.",
        "A test that only a gate runs must print the failure.",
        "A tool must use a timer only in a test.", "Code must be a test.",
        "Code must not use a tool that no test runs.",
        "When no gate runs, an author must run each test.",
        "When a test does not fail, a gate must run the tool to test code.",
        "A test that never fails must lower the baseline.",
        "When a gate never fails, an author must write a large test."}) {
    EXPECT_THAT(Read(text), IsOk()) << text;
  }
}

TEST(ParseRuleSentenceTest, RefusesAWordThatIsNotListed) {
  EXPECT_THAT(Read("An agent must not nuke a branch."),
              Refused("has 'nuke' where a verb of the word list"));
  EXPECT_THAT(Read("An agent must not create a gizmo."),
              Refused("has 'gizmo' where a term of the word list"));
}

struct Unlisted {
  std::string_view name;
  std::string_view sentence;  // with the word `gizmo`, which no list has
};

class UnlistedNounTest : public testing::TestWithParam<Unlisted> {};

// The nouns that stand inside a phrase, another noun or a condition are read as
// strictly as the others.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(UnlistedNounTest, IsRefused) {
  EXPECT_THAT(Read(GetParam().sentence),
              Refused("has 'gizmo' where a term of the word list"));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, UnlistedNounTest,
    testing::Values(
        Unlisted{"InAPhrase", "Code must use a timer in a gizmo."},
        Unlisted{"InAPhraseBeforeTheVerb",
                 "An agent in a gizmo must run a test."},
        Unlisted{"InAPhraseOfACondition",
                 "When an agent pushes a branch in a gizmo, the agent must run "
                 "a test."},
        Unlisted{"AfterOf", "An agent must quote the failure of the gizmo."},
        Unlisted{"AfterThat",
                 "An agent must run a test that the gizmo runs."},
        Unlisted{"AfterBefore",
                 "Before the gizmo, an agent must run a test."}),
    bedrock::CaseName());

TEST(ParseRuleSentenceTest, RefusesAConditionWithNoVerb) {
  EXPECT_THAT(Read("When a test, an author must fix the test."),
              Refused("has ',' where a verb of the word list"));
  EXPECT_THAT(Read("When a test does fail, an author must fix the test."),
              Refused("has 'fail' where 'not'"));
  EXPECT_THAT(Read("When a test does not nuke, an author must fix the test."),
              Refused("has 'nuke' where a verb of the word list"));
}

TEST(ParseRuleSentenceTest, RefusesAGrammarWordInTheWrongPlace) {
  EXPECT_THAT(Read("of a test."), Refused("has 'of' where a term"));
  EXPECT_THAT(Read("An agent must push only main."),
              Refused("has 'only' where a term"));
  EXPECT_THAT(Read("An agent must print, a test."),
              Refused("has ',' where a term"));
}

TEST(ParseRuleSentenceTest, NamesTheWordToUse) {
  EXPECT_THAT(Read("An agent must not create a worktree."),
              Refused("has 'worktree' where a term of the word list should "
                      "stand; say 'checkout'"));
}

TEST(ParseRuleSentenceTest, RefusesASentenceThatIsNoRule) {
  EXPECT_THAT(Read("An agent must run a test"), Refused("full stop"));
  EXPECT_THAT(Read("Code must contain no timer."),
              Refused("has 'no' where a noun that is not denied"));
  EXPECT_THAT(Read("An agent runs a test."), Refused("has 'runs' where"));
  EXPECT_THAT(Read("Only an agent must run a test."), Refused("'may'"));
  EXPECT_THAT(Read("An agent must"), Refused("full stop"));
  EXPECT_THAT(Read("An agent must."), Refused("ends where a verb"));
  EXPECT_THAT(Read("An agent must run a test the tool."),
              Refused("has 'the' where a preposition"));
  EXPECT_THAT(Read("When a test fails the author must fix the test."),
              Refused("a comma"));
  EXPECT_THAT(Read("Code must use `Status."), Refused("backtick"));
  EXPECT_THAT(Read("."), Refused("ends where a term"));
}

struct TwoRules {
  std::string_view name;
  std::string_view first;
  std::string_view second;
  RuleRelation relation;
};

class RelationOfTwoRulesTest : public testing::TestWithParam<TwoRules> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RelationOfTwoRulesTest, IsAsListed) {
  EXPECT_THAT(Relation(GetParam().first, GetParam().second),
              IsOkAndHolds(GetParam().relation));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, RelationOfTwoRulesTest,
    testing::Values(
        TwoRules{"APermissionConflictsWithTheSameBan",
                 "Code may contain a timer.", "Code must not contain a timer.",
                 RuleRelation::kConflict},
        TwoRules{"ABanConflictsWithANarrowerDuty",
                 "Code must not contain a timer.",
                 "Code must contain a timeout.", RuleRelation::kConflict},
        TwoRules{"APermissionOfAnotherThing", "Code may contain a string.",
                 "Code must not contain a timer.", RuleRelation::kNone},
        TwoRules{"ADutyTowardsEachThingConflictsWithABanOnSome",
                 "The gate must run each test.",
                 "The gate must not run a large test.",
                 RuleRelation::kConflict},
        TwoRules{"ADutyTowardsAnyThingConflictsWithABanOnSome",
                 "The gate must run any test.",
                 "The gate must not run a large test.",
                 RuleRelation::kConflict},
        TwoRules{"ADutyTowardsOneThingAndABanOnSome",
                 "The gate must run a test.",
                 "The gate must not run a large test.", RuleRelation::kNone},
        TwoRules{"WhatOnlyOneMayDoConflictsWithAnothersPermission",
                 "A cloud thread may push a branch.",
                 "Only a reviewer may push a branch.", RuleRelation::kConflict},
        TwoRules{"WhatOnlyOneMayDoConflictsWithWhatOnlyAnotherMay",
                 "Only an author may push main.",
                 "Only a reviewer may push a branch.", RuleRelation::kConflict},
        TwoRules{"WhatOnlyOneMayDoAndTheDutyOfThatOne",
                 "A reviewer must push main.",
                 "Only a reviewer may push a branch.", RuleRelation::kNone},
        TwoRules{"ANarrowerBanRepeatsABroaderOne",
                 "An author must not push main.",
                 "An agent must not push a branch.", RuleRelation::kRepeats},
        TwoRules{"ABroaderBanDoesNotRepeatANarrowerOne",
                 "An agent must not push a branch.",
                 "An author must not push main.", RuleRelation::kNone},
        TwoRules{"ABanRepeatsItself", "An agent must not push a branch.",
                 "An agent must not push a branch.", RuleRelation::kRepeats},
        TwoRules{"ABroaderDutyRepeatsANarrowerOne",
                 "An author must write a test.",
                 "An author must write a large test.", RuleRelation::kRepeats},
        TwoRules{"ANarrowerDutyDoesNotRepeatABroaderOne",
                 "An author must write a large test.",
                 "An author must write a test.", RuleRelation::kNone},
        TwoRules{"ADutyTowardsEachOfSomeRepeatsOneTowardsEach",
                 "The gate must run each large test.",
                 "The gate must run each test.", RuleRelation::kRepeats},
        TwoRules{"ABanUnderOneConditionRepeatsABroaderOne",
                 "When a test fails, an author must not push a branch.",
                 "When a test fails, an agent must not push a branch.",
                 RuleRelation::kRepeats},
        TwoRules{"APermissionUnderOneConditionConflictsWithABan",
                 "When a test fails, an author may push a branch.",
                 "When a test fails, an agent must not push a branch.",
                 RuleRelation::kConflict},
        TwoRules{
            "ADutyTowardsTwoThingsHoldsForEach", "An author must write a tool.",
            "An author must write a test and a tool.", RuleRelation::kRepeats},
        TwoRules{"ADutyTowardsTwoThingsConflictsWithABanOnOne",
                 "An author must write a test and a tool.",
                 "An author must not write a tool.", RuleRelation::kConflict},
        TwoRules{"ADutyInTwoPlacesDoesNotFollowFromADutyInOne",
                 "An author must run the tool in a test and a gate.",
                 "An author must run the tool in a test.", RuleRelation::kNone},
        TwoRules{"ABanOnTwoPlacesAtOnceDoesNotFollowFromABanOnAThird",
                 "Code must not use a tool in a string and a gate.",
                 "Code must not use a tool in a test.", RuleRelation::kNone},
        TwoRules{"ADutyInOnePlaceOnlyDoesNotFollowFromOneInABroader",
                 "Code must use a timer only in a large test.",
                 "Code must use a timer only in a test.", RuleRelation::kNone},
        TwoRules{"ADefinitionIsComparedWithNothing",
                 "A timeout is not a time bound.",
                 "Code must not depend on a timeout.", RuleRelation::kNone}),
    bedrock::CaseName());

TEST(CompareRulesTest, WhatOnlyTwoMayDoIsLeftToEachOfThem) {
  constexpr std::string_view kTwo =
      "Only a reviewer or a cloud thread may push a branch.";
  EXPECT_THAT(Relation("A cloud thread may push main.", kTwo),
              IsOkAndHolds(RuleRelation::kNone));
  EXPECT_THAT(Relation("A reviewer must push main.", kTwo),
              IsOkAndHolds(RuleRelation::kNone));
  EXPECT_THAT(Relation("An author may push main.", kTwo),
              IsOkAndHolds(RuleRelation::kConflict));
  EXPECT_THAT(Relation("Only a reviewer may push main.", kTwo),
              IsOkAndHolds(RuleRelation::kNone));
  EXPECT_THAT(Relation(kTwo, "Only a reviewer may push a branch."),
              IsOkAndHolds(RuleRelation::kRepeats));
}

TEST(CompareRulesTest, WhatNarrowsANounNarrowsARule) {
  constexpr std::string_view kBan =
      "An agent must not push the branch of an author.";
  EXPECT_THAT(Relation("An agent may push the main of an author.", kBan),
              IsOkAndHolds(RuleRelation::kConflict));
  EXPECT_THAT(Relation("An agent may push the main of a reader.", kBan),
              IsOkAndHolds(RuleRelation::kNone));
}

TEST(CompareRulesTest, AStateNarrowsARule) {
  constexpr std::string_view kFirst = "An agent must first run a test.";
  EXPECT_THAT(Relation("An author must first run a test.", kFirst),
              IsOkAndHolds(RuleRelation::kRepeats));
  EXPECT_THAT(Relation(kFirst, "An agent must run a test."),
              IsOkAndHolds(RuleRelation::kNone));
}

TEST(CompareRulesTest, AConditionNarrowsARule) {
  constexpr std::string_view kAlways = "An agent must not push main.";
  constexpr std::string_view kSometimes =
      "When a test fails, an agent must not push main.";
  EXPECT_THAT(Relation(kSometimes, kAlways),
              IsOkAndHolds(RuleRelation::kRepeats));
  EXPECT_THAT(Relation(kAlways, kSometimes), IsOkAndHolds(RuleRelation::kNone));
  EXPECT_THAT(Relation("An agent may push main.", kSometimes),
              IsOkAndHolds(RuleRelation::kNone));
}

TEST(CompareRulesTest, APhraseNarrowsARule) {
  constexpr std::string_view kBan = "Code must not use a timer in a test.";
  EXPECT_THAT(Relation("Code may use a timer in a large test.", kBan),
              IsOkAndHolds(RuleRelation::kConflict));
  EXPECT_THAT(Relation("Code may use a timer in a tool.", kBan),
              IsOkAndHolds(RuleRelation::kNone));
  EXPECT_THAT(Relation("Code may use a timer.", kBan),
              IsOkAndHolds(RuleRelation::kNone));
}

TEST(CompareRulesTest, APhraseThatExcludesIsNotNarrowedByANarrowerNoun) {
  for (std::string_view phrase : {"without", "outside", "before", "until"}) {
    std::string broad =
        absl::StrCat("An agent must not push main ", phrase, " a test.");
    std::string narrow =
        absl::StrCat("An agent must not push main ", phrase, " a large test.");
    EXPECT_THAT(Relation(narrow, broad), IsOkAndHolds(RuleRelation::kNone))
        << phrase;
    EXPECT_THAT(Relation(broad, narrow), IsOkAndHolds(RuleRelation::kNone))
        << phrase;
  }
}

TEST(CompareRulesTest, APermissionOnlySomewhereRepeatsNoBroaderOne) {
  constexpr std::string_view kNarrow =
      "Code may use a timer only in a large test.";
  EXPECT_THAT(Relation(kNarrow, "Code may use a timer only in a test."),
              IsOkAndHolds(RuleRelation::kNone));
  EXPECT_THAT(Relation(kNarrow, "Code may use a timer."),
              IsOkAndHolds(RuleRelation::kNone));
  EXPECT_THAT(
      Relation(kNarrow, "Code may use a tool or a timer only in a large test."),
      IsOkAndHolds(RuleRelation::kRepeats));
}

TEST(CompareRulesTest, ADutyWithAChoiceIsNotADutyToTakeOneOfThem) {
  for (std::string_view choice : {"An author must write a test or a tool.",
                                  "An author should write a test or a tool.",
                                  "An author must write, run or fix a test.",
                                  "An author or a tool must write a test."}) {
    std::string duty = absl::StrContains(choice, "should")
                           ? "An author should write a test."
                           : "An author must write a test.";
    EXPECT_THAT(Relation(duty, choice), IsOkAndHolds(RuleRelation::kNone))
        << choice;
    EXPECT_THAT(Relation(choice, duty), IsOkAndHolds(RuleRelation::kRepeats))
        << choice;
    EXPECT_THAT(Relation(choice, "An author must not write a test."),
                IsOkAndHolds(RuleRelation::kNone))
        << choice;
  }
}

TEST(CompareRulesTest, ADutyWithAChoiceConflictsWithABanOnEachPartOfIt) {
  EXPECT_THAT(Relation("An author must write a test or a tool.",
                       "An author must not write a tool or a test."),
              IsOkAndHolds(RuleRelation::kConflict));
}

TEST(CompareRulesTest, ADutyOfAGroupConflictsWithABanOnAMember) {
  EXPECT_THAT(
      Relation("An agent must push main.", "An author must not push main."),
      IsOkAndHolds(RuleRelation::kConflict));
  EXPECT_THAT(Relation("An agent should push main.",
                       "An author must not push a branch."),
              IsOkAndHolds(RuleRelation::kConflict));
  EXPECT_THAT(
      Relation("An agent may push main.", "An author must not push main."),
      IsOkAndHolds(RuleRelation::kNone));
  EXPECT_THAT(
      Relation("An agent must push a branch.", "An author must not push main."),
      IsOkAndHolds(RuleRelation::kNone));
}

TEST(CompareRulesTest, ADutyConflictsWithABanUnderACondition) {
  constexpr std::string_view kDuty = "An agent must run the test.";
  EXPECT_THAT(
      Relation(kDuty, "When a test fails, an agent must not run the test."),
      IsOkAndHolds(RuleRelation::kConflict));
  EXPECT_THAT(Relation("When a test fails, an agent must run the test.",
                       "When a gate fails, an agent must not run the test."),
              IsOkAndHolds(RuleRelation::kNone));
  EXPECT_THAT(
      Relation(kDuty, "When a test fails, only a reviewer may run the test."),
      IsOkAndHolds(RuleRelation::kConflict));
}

TEST(CompareRulesTest, ADutyTowardsEachThingIsOneWithShouldToo) {
  EXPECT_THAT(Relation("The gate should run each test.",
                       "The gate must not run a large test."),
              IsOkAndHolds(RuleRelation::kConflict));
  EXPECT_THAT(Relation("An agent must run each test.",
                       "Only a reviewer may run a large test."),
              IsOkAndHolds(RuleRelation::kConflict));
  EXPECT_THAT(Relation("The gate must run each test.",
                       "The gate must not run a large test in a tool."),
              IsOkAndHolds(RuleRelation::kNone));
}

constexpr std::string_view kVerbs = R"(
verb change changes
verb fix fixes : change
verb mend mends : fix
verb edit edits : change, mend
verb alter alters : modify
verb modify modifies : alter
verb have has
verb lack lacks : not have
verb exist exists : be
)";

TEST(VerbRelationTest, GivesTheBaseFormOfAFormAfterIt) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kVerbs));
  EXPECT_EQ(words.VerbBase("fixes"), "fix");
  EXPECT_EQ(words.VerbBase("has"), "have");
  EXPECT_EQ(words.VerbBase("is"), "be");
  EXPECT_EQ(words.VerbBase("fix"), "fix");
  EXPECT_EQ(words.VerbBase("agent"), "agent");
}

TEST(VerbRelationTest, AKindIsAKindOfWhatItsKindIs) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kVerbs));
  EXPECT_TRUE(words.IsVerbKindOf("fix", "fix"));
  EXPECT_TRUE(words.IsVerbKindOf("mend", "change"));
  EXPECT_TRUE(words.IsVerbKindOf("edit", "fix"));
  EXPECT_TRUE(words.IsVerbKindOf("exist", "be"));
  EXPECT_FALSE(words.IsVerbKindOf("change", "fix"));
  EXPECT_FALSE(words.IsVerbKindOf("lack", "have"));
}

TEST(VerbRelationTest, VerbsThatNameEachOtherAreSynonymsAndTheSearchEnds) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kVerbs));
  EXPECT_TRUE(words.IsVerbKindOf("alter", "modify"));
  EXPECT_TRUE(words.IsVerbKindOf("modify", "alter"));
  EXPECT_FALSE(words.IsVerbKindOf("alter", "change"));
}

TEST(VerbRelationTest, GivesTheVerbThatAVerbNegates) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kVerbs));
  EXPECT_EQ(words.Negates("lack"), "have");
  EXPECT_EQ(words.Negates("have"), std::nullopt);
  EXPECT_EQ(words.Negates("fix"), std::nullopt);
}

struct BadList {
  std::string_view name;
  std::string_view list;
  std::string_view refusal;
};

class RefusedVerbListTest : public testing::TestWithParam<BadList> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RefusedVerbListTest, IsRefused) {
  EXPECT_THAT(WordList::Parse(GetParam().list), Refused(GetParam().refusal));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, RefusedVerbListTest,
    testing::Values(
        BadList{"AKindThatIsNotListed", "verb fix fixes : change",
                "'change', a kind of which is 'fix', is no verb of the list"},
        BadList{"TwoTermsThatAreKindsOfEachOther",
                "term proof : check\nterm check : proof",
                "'check' is a kind of itself, as it is one of 'proof'"},
        // The search from `a1` goes round without coming back to it.
        BadList{"ATermOfWhichTheKindsGoRound",
                "term a1 : b1\nterm b1 : c1\nterm c1 : b1",
                "'b1' is a kind of itself, as it is one of 'c1'"},
        BadList{"ATermThatIsAKindOfOneThatEndsWithIt",
                "term failing test\nterm test : failing test",
                "'test' is a kind of itself, as it is one of 'failing test'"},
        BadList{"ANegatedVerbThatIsNotListed", "verb lack lacks : not have",
                "'have', which 'lack' negates, is no verb of the list"},
        BadList{"ANegationWithAList",
                "verb have has\nverb lack lacks : not have, have",
                "line 2: is none of"},
        BadList{"AListWithANegation",
                "verb have has\nverb lack lacks : have, not have",
                "line 2: is none of"},
        BadList{"ANegationOfNothing", "verb lack lacks : not",
                "line 1: is none of"},
        BadList{"ANegationThatEndsWithAComma",
                "verb have has\nverb lack lacks : not have,",
                "line 2: is none of"},
        BadList{"AnEmptyListOfKinds", "verb fix fixes : ,",
                "line 1: is none of"},
        BadList{"ANegatedStateThatIsNotListed",
                "state impossible : not possible",
                "'possible', which 'impossible' negates, is no state of the "
                "list"},
        BadList{"TwoStatesThatNegateEachOther",
                "state possible : not impossible\n"
                "state impossible : not possible",
                "'possible', which 'impossible' negates, negates another "
                "state"},
        BadList{"TwoVerbsThatNegateEachOther",
                "verb fail fails : not pass\nverb pass passes : not fail",
                "'pass', which 'fail' negates, negates another verb"},
        BadList{"AStateThatNegatesItself", "state possible : not possible",
                "'possible', which 'possible' negates, negates another "
                "state"},
        BadList{"AStateThatNegatesNothing", "state impossible : not",
                "line 1: is none of"},
        BadList{"AStateThatNegatesTwo",
                "state possible\nstate likely\n"
                "state impossible : not possible, likely",
                "line 3: is none of"},
        BadList{"AStateThatIsListedTwice", "state possible\nstate possible",
                "line 2: 'state possible' says again"},
        BadList{"AStateThatIsAKindOfAnother",
                "state possible\nstate likely : possible",
                "line 2: is none of"},
        BadList{"TwoVerbsWithOneForm", "verb fix fixes\nverb fixe fixes",
                "line 2: 'fixes' is the form of both 'fix' and 'fixe'"}),
    bedrock::CaseName());

absl::StatusOr<RuleClause> ReadClause(std::string_view text) {
  ASSIGN_OR_RETURN(WordList words, Words());
  return ParseRuleClause(text, words);
}

// The one element of `all`, or an empty one after a failure.
template <typename T>
T Only(const std::vector<T> &all) {
  EXPECT_THAT(all, SizeIs(1));
  return all.size() == 1 ? all.front() : T();
}

TEST(RuleStructureTest, KeepsTheClauseOfAWhen) {
  ASSERT_OK_AND_ASSIGN(
      RuleSentence rule,
      Read("When a machine has KVM, an agent must run Bazel with KVM."));
  EXPECT_EQ(rule.condition_word, "when");
  EXPECT_FALSE(rule.negated);
  RuleClause when = Only(rule.when);
  EXPECT_THAT(when.subjects, ElementsAre(Term("machine")));
  EXPECT_EQ(when.verb, "have");
  EXPECT_THAT(when.objects, ElementsAre(Term("KVM")));
  EXPECT_FALSE(when.negated);
  EXPECT_EQ(when.text, "a machine has KVM");
}

TEST(RuleStructureTest, KeepsTheClauseOfABeforeAndTheOfOfItsRule) {
  ASSERT_OK_AND_ASSIGN(
      RuleSentence rule,
      Read("Before an agent removes a checkout, the agent must stop the Bazel "
           "server of the checkout."));
  EXPECT_EQ(rule.condition_word, "before");
  RuleClause before = Only(rule.when);
  EXPECT_THAT(before.subjects, ElementsAre(Term("agent")));
  EXPECT_EQ(before.verb, "remove");
  EXPECT_THAT(before.objects, ElementsAre(Term("checkout")));
  RuleNoun server = Only(rule.objects);
  EXPECT_EQ(server.term, "Bazel server");
  EXPECT_THAT(server.of, ElementsAre(Term("checkout")));
  EXPECT_THAT(server.that, IsEmpty());
}

TEST(RuleStructureTest, ABareNounOfAConditionHasNoVerb) {
  ASSERT_OK_AND_ASSIGN(RuleSentence rule,
                       Read("After the one-off run, the agent must delete the "
                            "software."));
  EXPECT_EQ(rule.condition_word, "after");
  RuleClause after = Only(rule.when);
  EXPECT_THAT(after.subjects, ElementsAre(Term("one-off run")));
  EXPECT_THAT(after.verb, IsEmpty());
  EXPECT_EQ(after.text, "the one-off run");
}

TEST(RuleStructureTest, NoBeforeTheSubjectOfAThatClauseDeniesIt) {
  ASSERT_OK_AND_ASSIGN(
      RuleSentence rule,
      Read("An author must write a kernel value that no package ships."));
  RuleNoun value = Only(rule.objects);
  EXPECT_FALSE(value.none);
  RuleClause that = Only(value.that);
  RuleNoun package = Only(that.subjects);
  EXPECT_EQ(package.term, "package");
  EXPECT_TRUE(package.none);
  EXPECT_EQ(that.verb, "ship");
  EXPECT_THAT(that.objects, IsEmpty());
  EXPECT_EQ(that.text, "no package ships");
}

// `is not` negates a sentence, which then has no condition, and `must not` is
// a ban, not a negation.
TEST(RuleStructureTest, NeverDoesNotAndIsNotNegate) {
  ASSERT_OK_AND_ASSIGN(RuleSentence definition,
                       Read("A timeout is not a time bound."));
  EXPECT_TRUE(definition.negated);
  EXPECT_THAT(definition.condition_word, IsEmpty());
  EXPECT_THAT(definition.when, IsEmpty());
  ASSERT_OK_AND_ASSIGN(RuleSentence ban,
                       Read("A timeout must not be a time bound."));
  EXPECT_FALSE(ban.negated);

  for (std::string_view condition :
       {"When a gate never fails", "When a gate does not fail"}) {
    ASSERT_OK_AND_ASSIGN(
        RuleSentence rule,
        Read(absl::StrCat(condition, ", an author must run a test.")));
    RuleClause when = Only(rule.when);
    EXPECT_TRUE(when.negated) << condition;
    EXPECT_EQ(when.verb, "fail") << condition;
  }
}

TEST(RuleStructureTest, KeepsAThatInsideAnOf) {
  ASSERT_OK_AND_ASSIGN(
      RuleSentence rule,
      Read("A commit must quote the failure of a test that only a gate runs."));
  RuleNoun failure = Only(rule.objects);
  EXPECT_EQ(failure.qualifier, "of a test that only a gate runs");
  RuleNoun test = Only(failure.of);
  RuleClause that = Only(test.that);
  EXPECT_TRUE(that.only);
  EXPECT_THAT(that.subjects, ElementsAre(Term("gate")));
  EXPECT_EQ(that.verb, "run");
}

TEST(ParseRuleClauseTest, ReadsOneClause) {
  ASSERT_OK_AND_ASSIGN(
      RuleClause clause,
      ReadClause("An agent pushes a branch or main durable in a test."));
  EXPECT_THAT(clause.subjects, ElementsAre(Term("agent")));
  EXPECT_FALSE(clause.only);
  EXPECT_FALSE(clause.negated);
  EXPECT_EQ(clause.verb, "push");
  EXPECT_THAT(clause.objects, ElementsAre(Term("branch"), Term("main")));
  EXPECT_TRUE(clause.either_object);
  EXPECT_THAT(clause.states, ElementsAre("durable"));
  EXPECT_THAT(clause.phrases,
              ElementsAre(Field(&RulePhrase::text, "in a test")));
  EXPECT_EQ(clause.text, "an agent pushes a branch or main durable in a test");
}

TEST(ParseRuleClauseTest, AnOrOfStatesJoinsNoObjects) {
  ASSERT_OK_AND_ASSIGN(RuleClause clause,
                       ReadClause("A test is first or durable."));
  EXPECT_EQ(clause.verb, "be");
  EXPECT_FALSE(clause.either_object);
  EXPECT_THAT(clause.states, ElementsAre("first", "durable"));
}

// The `or` stands before the first object, so it joins no two objects.
TEST(ParseRuleClauseTest, AnOrBeforeTheFirstObjectJoinsNoObjects) {
  ASSERT_OK_AND_ASSIGN(
      RuleClause clause,
      ReadClause("An agent pushes durable or main and a branch."));
  EXPECT_THAT(clause.objects, ElementsAre(Term("main"), Term("branch")));
  EXPECT_FALSE(clause.either_object);
}

TEST(ParseRuleClauseTest, RefusesWhatIsNotOneClause) {
  EXPECT_THAT(ReadClause("An agent pushes main"), Refused("full stop"));
  EXPECT_THAT(ReadClause("An agent must push main."),
              Refused("has 'must' where a verb of the word list"));
  EXPECT_THAT(ReadClause("An agent pushes main, a test fails."),
              Refused("has ',' where the end"));
  EXPECT_THAT(ReadClause("When a test fails."),
              Refused("has 'when' where a term"));
}

}  // namespace
}  // namespace groundrules
