// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: each claim is of the nouns, phrases and clauses
// that the parser makes of a sentence, which are std::string code that
// crux-llvm cannot run.
#include "groundrules/rule_kinds.h"

#include <string>
#include <string_view>

#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "groundrules/rule_language.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

constexpr std::string_view kWords = R"(
term agent
term author : agent
term branch
term change
term failing test
term gate
term machine
term proof
term test
term tool

verb change changes
verb delete deletes
verb fail fails
verb have has
verb lack lacks : not have
verb remove removes : delete
verb run runs
verb write writes

state durable
)";

// Two of one kind of thing, as words, and what is so of them.
struct Two {
  std::string name;
  std::string first;
  std::string second;
  bool so;
};

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
class NounsOpposedTest : public testing::TestWithParam<Two> {};

// The object of `An author must write ...`.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(NounsOpposedTest, SaysWhetherNoThingIsBoth) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kWords));
  ASSERT_OK_AND_ASSIGN(
      RuleSentence first,
      ParseRuleSentence("An author must write " + GetParam().first + ".",
                        words));
  ASSERT_OK_AND_ASSIGN(
      RuleSentence second,
      ParseRuleSentence("An author must write " + GetParam().second + ".",
                        words));
  Kinds kinds(words, {}, {});
  EXPECT_EQ(kinds.NounsOpposed(first.objects.front(), second.objects.front()),
            GetParam().so);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    KindsTest, NounsOpposedTest,
    testing::Values(
        Two{"DoesAndDoesNot", "a test that fails", "a test that does not fail",
            true},
        Two{"AVerbAndItsNegation", "a test that has a proof",
            "a test that lacks a proof", true},
        Two{"TheNegationFirst", "a test that lacks a proof",
            "a test that has a proof", true},
        Two{"BothDo", "a test that fails", "a test that fails", false},
        Two{"TwoVerbs", "a test that runs a tool",
            "a test that deletes a tool", false},
        Two{"ADeniedNegationIsNoOpposite", "a test that does not lack a proof",
            "a test that has a proof", false},
        Two{"OtherObjects", "a test that runs a tool",
            "a test that does not run a gate", false},
        Two{"OtherQualifiedObjects", "a test that runs a tool of a gate",
            "a test that does not run a tool of a proof", false},
        Two{"OneOfTwoObjects", "a test that runs a tool or a gate",
            "a test that does not run a tool and a gate", false},
        Two{"OfANarrowerThing", "a test that fails",
            "a failing test that does not fail", true},
        Two{"OtherSubjects", "a test that a gate runs",
            "a test that a tool does not run", false},
        Two{"OtherPhrases", "a test that fails in a gate",
            "a test that does not fail in a tool", false},
        Two{"OtherStates", "a test that does not fail durable",
            "a test that fails", false},
        Two{"OnlyOneSubject", "a test that only a gate runs",
            "a test that a gate does not run", false},
        Two{"OneSaysNothing", "a test that fails", "a test", false},
        Two{"UnrelatedThings", "a proof that fails",
            "a test that does not fail", false}),
    bedrock::CaseName());

class NounWithinTest : public testing::TestWithParam<Two> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(NounWithinTest, SaysWhetherEachOfTheFirstIsOneOfTheSecond) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kWords));
  ASSERT_OK_AND_ASSIGN(
      RuleSentence first,
      ParseRuleSentence("An author must write " + GetParam().first + ".",
                        words));
  ASSERT_OK_AND_ASSIGN(
      RuleSentence second,
      ParseRuleSentence("An author must write " + GetParam().second + ".",
                        words));
  Kinds kinds(words, {}, {});
  EXPECT_EQ(kinds.NounWithin(first.objects.front(), second.objects.front()),
            GetParam().so);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    KindsTest, NounWithinTest,
    testing::Values(
        Two{"ThatANarrowerVerb", "a test that removes a tool",
            "a test that deletes a tool", true},
        Two{"ThatABroaderVerb", "a test that deletes a tool",
            "a test that removes a tool", false},
        Two{"ThatDoesNotDoTheBroader", "a test that does not delete a tool",
            "a test that does not remove a tool", true},
        Two{"ThatDoesNotDoTheNarrower", "a test that does not remove a tool",
            "a test that does not delete a tool", false},
        Two{"ThatDoesAndThatDoesNot", "a test that fails",
            "a test that does not fail", false},
        Two{"ThatSaysNothing", "a test", "a test that fails", false},
        Two{"ThatHasOneOfTheObjects", "a test that runs a tool",
            "a test that runs a tool or a gate", true},
        Two{"ThatHasEitherObject", "a test that runs a tool or a gate",
            "a test that runs a tool", false},
        Two{"ThatHasAState", "a test that runs a tool durable",
            "a test that runs a tool", true},
        Two{"ThatLacksAState", "a test that runs a tool",
            "a test that runs a tool durable", false},
        Two{"ThatHasAPhrase", "a test that runs a tool in a gate",
            "a test that runs a tool", true},
        Two{"ThatLacksAPhrase", "a test that runs a tool",
            "a test that runs a tool in a gate", false},
        Two{"ThatHasANarrowerPhrase", "a test that runs a tool in a failing test",
            "a test that runs a tool in a test", true},
        Two{"ThatHasAnotherSubject", "a test that a gate runs",
            "a test that a tool runs", false},
        Two{"ThatHasASubject", "a test that a gate runs",
            "a test that runs", false},
        Two{"ThatOnlyOneDoes", "a test that only a gate runs",
            "a test that a gate runs", false},
        Two{"ThatOneDoesAndOnlyOneDoes", "a test that a gate runs",
            "a test that only a gate runs", false}),
    bedrock::CaseName());

class PhraseWithinTest : public testing::TestWithParam<Two> {};

// The phrase of `An author must run a tool ...`.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PhraseWithinTest, SaysWhetherDoneSoIsDoneAsTheSecondSays) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kWords));
  ASSERT_OK_AND_ASSIGN(
      RuleSentence first,
      ParseRuleSentence("An author must run a tool " + GetParam().first + ".",
                        words));
  ASSERT_OK_AND_ASSIGN(
      RuleSentence second,
      ParseRuleSentence("An author must run a tool " + GetParam().second + ".",
                        words));
  Kinds kinds(words, {}, {});
  EXPECT_EQ(
      kinds.PhraseWithin(first.phrases.front(), second.phrases.front()),
      GetParam().so);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    KindsTest, PhraseWithinTest,
    testing::Values(
        Two{"TheSameWords", "without a proof", "without a proof", true},
        Two{"ANarrowerNoun", "in a failing test", "in a test", true},
        Two{"OtherPreposition", "in a failing test", "on a test", false},
        Two{"AllOfTheFirst", "in a test and a tool", "in a test", false},
        Two{"AllOfTheSecond", "in a test", "in a test and a tool", false},
        Two{"Only", "only in a failing test", "only in a test", false},
        Two{"Excluding", "without a failing test", "without a test", false}),
    bedrock::CaseName());

class PhrasesOpposedTest : public testing::TestWithParam<Two> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PhrasesOpposedTest, SaysWhetherNothingIsDoneBothWays) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kWords));
  ASSERT_OK_AND_ASSIGN(
      RuleSentence first,
      ParseRuleSentence("An author must run a tool " + GetParam().first + ".",
                        words));
  ASSERT_OK_AND_ASSIGN(
      RuleSentence second,
      ParseRuleSentence("An author must run a tool " + GetParam().second + ".",
                        words));
  Kinds kinds(words, {}, {});
  EXPECT_EQ(
      kinds.PhrasesOpposed(first.phrases.front(), second.phrases.front()),
      GetParam().so);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    KindsTest, PhrasesOpposedTest,
    testing::Values(
        Two{"WithAndWithout", "with a test", "without a test", true},
        Two{"WithoutAndWith", "without a test", "with a test", true},
        Two{"NeitherIsWith", "in a test", "without a test", false},
        Two{"NeitherIsWithout", "with a test", "in a test", false},
        Two{"WithoutBothMayHaveOne", "with a test", "without a test and a tool",
            false},
        Two{"WithOneOfThemLacked", "with a test and a tool", "without a test",
            true},
        Two{"EitherOfThemLacked", "with a test or a tool", "without a test",
            false}),
    bedrock::CaseName());

class ThingsOverTest : public testing::TestWithParam<Two> {};

// The subject of `... must run a tool.`: things of one term are apart if they
// are over things that cannot be one.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(ThingsOverTest, AreApartIfWhatTheyAreOverIs) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kWords));
  ASSERT_OK_AND_ASSIGN(
      RuleSentence first,
      ParseRuleSentence(GetParam().first + " must run a tool.", words));
  ASSERT_OK_AND_ASSIGN(
      RuleSentence second,
      ParseRuleSentence(GetParam().second + " must run a tool.", words));
  Kinds kinds(words, {}, {});
  EXPECT_EQ(
      kinds.NounsOpposed(first.subjects.front(), second.subjects.front()),
      GetParam().so);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    KindsTest, ThingsOverTest,
    testing::Values(
        Two{"TwoThings", "A change over a machine", "A change over a proof",
            true},
        Two{"OneThing", "A change over a machine", "A change over a machine",
            false},
        Two{"OneOverNothing", "A change over a machine", "A change in a proof",
            false},
        // The phrase of the list is in the words of each subject of it, which
        // says nothing that can be compared.
        Two{"UnstructuredFirst",
            "A test that fails, and a proof in a gate",
            "A test that does not fail", false},
        Two{"UnstructuredSecond", "A test that does not fail",
            "A test that fails, and a proof in a gate", false}),
    bedrock::CaseName());

// Each is a kind of the other: the search must not go round.
TEST(KindsTest, EndsTheSearchOfDefinitionsThatGoRound) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse(kWords));
  Kinds kinds(words, {{"proof", "gate"}, {"gate", "proof"}}, {});
  EXPECT_TRUE(kinds.IsKind("proof", "gate"));
  EXPECT_FALSE(kinds.IsKind("proof", "tool"));
}

}  // namespace
}  // namespace groundrules
