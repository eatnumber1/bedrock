// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: each claim is what Z3, a program, answers for the
// formulas of a scene. crux-llvm starts no program, and cannot run the
// std::string code that makes the formulas where a fake solver answers.
#include "groundrules/rule_logic.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/status.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "groundrules/rule_examples.h"
#include "groundrules/rule_expand.h"
#include "groundrules/rule_language.h"
#include "groundrules/rule_solver.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

constexpr int kThreads = 4;

using ::testing::AllOf;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using ::testing::UnorderedElementsAreArray;

constexpr std::string_view kWords = R"(
term agent
term author : agent
term reviewer : agent
term Bazel
term branch
term main : branch
term bug
term change
term code
term document
term failing proof
term failing test
term class
term gate
term KVM
term large test
term machine
term proof
term script test : code
term struct
term symbol
term test
term tool

verb approve approves
verb change changes
verb delete deletes
verb fail fails : not pass
verb fit fits
verb fix fixes
verb have has
verb lack lacks : not have
verb pass passes
verb push pushes
verb remove removes : delete
verb run runs
verb write writes

state absent
state atomic
state durable
state impossible : not possible
state possible
state present
)";

// A sentence, and the file it stands in.
struct Said {
  std::string file;
  std::string text;
  std::vector<std::string> exception_to{};
};

Said A(std::string text) { return {.file = "a", .text = std::move(text)}; }
Said B(std::string text) { return {.file = "b", .text = std::move(text)}; }
Said C(std::string text) { return {.file = "c", .text = std::move(text)}; }

struct Rules {
  WordList words;
  std::vector<LogicRule> rules;
};

absl::StatusOr<Rules> Parsed(const std::vector<Said> &said) {
  ASSIGN_OR_RETURN(WordList words, WordList::Parse(kWords));
  Rules parsed{.words = words, .rules = {}};
  for (const Said &one : said) {
    ASSIGN_OR_RETURN(RuleSentence sentence, ParseRuleSentence(one.text, words));
    parsed.rules.push_back(
        {.id = one.file, .exception_to = one.exception_to, .sentence = sentence});
  }
  return parsed;
}

std::vector<std::string> Cited(const std::vector<Said> &said) {
  std::vector<std::string> cited;
  cited.reserve(said.size());
  for (const Said &one : said) {
    cited.push_back(absl::StrCat(one.file, ": ", one.text));
  }
  return cited;
}

testing::Matcher<Finding> IsFinding(Finding::Kind kind,
                                    const std::vector<Said> &rules) {
  return AllOf(Field(&Finding::kind, kind),
               Field(&Finding::rules, UnorderedElementsAreArray(Cited(rules))));
}

absl::StatusOr<std::vector<Finding>> ContradictionsOf(
    const std::vector<Said> &said) {
  ASSIGN_OR_RETURN(Rules parsed, Parsed(said));
  RuleSolver solver(Z3_PATH);
  RuleLogic logic(parsed.rules, parsed.words, solver, kThreads);
  return logic.Contradictions();
}

struct Clash {
  std::string name;
  std::vector<Said> rules;
};

class ClashTest : public testing::TestWithParam<Clash> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(ClashTest, IsFoundAsAContradictionOfItsRules) {
  ASSERT_OK_AND_ASSIGN(std::vector<Finding> findings,
                       ContradictionsOf(GetParam().rules));
  EXPECT_THAT(findings, ElementsAre(IsFinding(Finding::Kind::kContradiction,
                                              GetParam().rules)));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    RuleLogicTest, ClashTest,
    testing::Values(
        Clash{.name = "TwoConditionsThatCanHoldTogether",
              .rules = {{"a",
                         "When an agent pushes a branch, the agent must run a "
                         "test."},
                        {"b",
                         "When an agent writes a document, the agent must not "
                         "run a test."}}},
        Clash{.name = "ABanBeforeWhatItsDutyIsOfAtAnyTime",
              .rules = {{"a",
                         "Before an agent pushes a branch, the agent must run "
                         "a test."},
                        {"b", "An agent must not run a test."}}},
        Clash{.name = "ADutyAndABanBeforeTheSame",
              .rules = {{"a",
                         "Before an agent pushes a branch, the agent must run "
                         "a test."},
                        {"b",
                         "Before an agent pushes a branch, the agent must not "
                         "run a test."}}},
        // No first push can be: each needs a run, and each run a push.
        Clash{.name = "TwoDutiesThatMustEachBeDoneBeforeTheOther",
              .rules = {{"a",
                         "Before an agent pushes a branch, the agent must run "
                         "a test."},
                        {"b",
                         "Before an agent runs a test, the agent must push a "
                         "branch."}}},
        Clash{.name = "ADutyThatMustBeDoneBeforeItself",
              .rules = {{"a",
                         "Before an agent runs a test, the agent must run the "
                         "test."}}},
        // Of each rule, one of the three is somebody else's.
        Clash{.name = "ThreeWhoWaitForEachOther",
              .rules = {{"a",
                         "Before an author pushes a branch, a reviewer must "
                         "approve a change."},
                        {"b",
                         "Before a reviewer approves a change, a gate must run "
                         "a test."},
                        {"c",
                         "Before a gate runs, an author must push a branch."}}},
        // No author that a condition names is known to be of a proof.
        Clash{.name = "FiveWhoWaitOfWhomOneIsQualified",
              .rules = {{"a",
                         "Before a gate pushes a branch, an author must run a "
                         "test."},
                        {"b",
                         "Before an author runs a test, an author of a proof "
                         "must write a document."},
                        {"c",
                         "Before an author writes a document, a machine must "
                         "approve a change."},
                        {"d",
                         "Before a machine approves a change, a tool must "
                         "delete a bug."},
                        {"e",
                         "Before a tool deletes a bug, a gate must push a "
                         "branch."}}},
        // The author has the duties of the agent too, so the ring closes only
        // the second time round.
        Clash{.name = "TwoDutiesOfWhichOneIsOfWhomItIsDoneTo",
              .rules = {{"a",
                         "Before an agent approves an author, the author must "
                         "run a test."},
                        {"b",
                         "Before an agent runs a test, the agent must approve "
                         "an author."}}},
        Clash{.name = "TwoDutiesTowardsEachThatWaitForTheOther",
              .rules = {{"a",
                         "Before an agent pushes a branch, the agent must run "
                         "each test."},
                        {"b",
                         "Before an agent runs a test, the agent must push "
                         "each branch."}}},
        // The agent of the first is the author or the reviewer, not both.
        Clash{.name = "OfTwoWhoCannotBeOne",
              .rules = {{"a",
                         "When an agent pushes a branch, the agent must run a "
                         "test."},
                        {"b",
                         "When an author writes a document, a reviewer must "
                         "not run a test."}}},
        Clash{.name = "ADutyThatSaysWhatNotToDoInstead",
              .rules = {{"a",
                         "When an author changes code, the author must write a "
                         "failing test."},
                        {"b",
                         "When a proof is possible, an author must write the "
                         "proof instead of a test."}}},
        Clash{.name = "AVerbThatIsAKindOfTheBannedOne",
              .rules = {{"a", "An author must remove a branch."},
                        {"b", "An author must not delete a branch."}}},
        Clash{.name = "ADutyTowardsEachAgainstABanOnSome",
              .rules = {{"a", "An author must delete each branch."},
                        {"b", "An author must not delete a main."}}},
        Clash{.name = "OnlyOneWhoMayAgainstAnothersDuty",
              .rules = {{"a", "Only a reviewer may approve a change."},
                        {"b", "An author must approve a change."}}},
        // The ban is of fewer, but of another file: no exception to the duty.
        Clash{.name = "ABanOnFewerOfAnotherFile",
              .rules = {{"a", "An author must write a test."},
                        {"b", "A `Status` author must not write a test."}}},
        Clash{.name = "ADutyThatShouldSayWhatNotToDoInstead",
              .rules = {{"a", "An author should write a test."},
                        {"b",
                         "An author should write a proof instead of a test."}}},
        Clash{.name = "ADutyWithOnlyThatSaysWhatNotToDoInstead",
              .rules = {{"a",
                         "A document must approve a proof only with a tool "
                         "instead of a change."},
                        {"b", "A document must approve a change."}}},
        Clash{.name = "OnlyOneWhoMayAndOnlySo",
              .rules =
                  {{"a",
                    "Only a reviewer may approve a change only with a gate."},
                   {"b", "A reviewer must approve a change."},
                   {"c", "A reviewer must not approve a change with a gate."}}},
        // Not only of the proofs that there are.
        Clash{.name = "ADutyToBeEachKind",
              .rules = {{"a", "A tool must be each proof."},
                        {"b", "A tool must not be a proof."}}},
        Clash{.name = "ADefinitionThatAThingIsNotBoth",
              .rules = {{"a", "A proof must be a `Status`."},
                        {"b", "A proof must be a `Backing`."},
                        {"c", "A `Status` is not a `Backing`."}}},
        Clash{.name = "ADutyTowardsEachAgainstABanOnAny",
              .rules = {{"a", "An author must delete each branch."},
                        {"b", "An author must not delete."}}},
        // No exception: the duty holds where the ban's condition does not.
        Clash{.name = "ADutyOfOneFileWithNoCondition",
              .rules = {{"a", "An agent must push a main."},
                        {"a",
                         "When a gate fails, an agent must not push a "
                         "branch."}}},
        Clash{.name = "ADutyOfOneFileWhoseConditionDeniesNothing",
              .rules = {{"a", "When a gate fails, an agent must push a main."},
                        {"a",
                         "When a gate does not run, an agent must not push a "
                         "branch."}}},
        Clash{.name = "ADutyOfOneFileThatDeniesLess",
              .rules = {{"a",
                         "When an author does not remove a branch, an agent "
                         "must push a main."},
                        {"a",
                         "When an author does not delete a branch, an agent "
                         "must not push a branch."}}},
        // Both hold of an author who deletes a test and does not remove it.
        Clash{.name = "ADutyOfOneFileWhoseConditionDeniesAndTheBansDoesNot",
              .rules = {{"a",
                         "When an author does not remove a test, an agent "
                         "must push a main."},
                        {"a",
                         "When an author deletes a test, an agent must not "
                         "push a branch."}}},
        // Neither takes anybody out of the duty.
        Clash{.name = "ADutyAndAnOnlyOfOneFile",
              .rules = {{"a", "An author must write a test with a tool."},
                        {"a",
                         "A `Status` author must not write a test only with a "
                         "tool."}}},
        Clash{.name = "ADutyAndABanInsteadOfOneFile",
              .rules = {{"a", "An author must write a test."},
                        {"a",
                         "A `Status` author must not write a test instead of a "
                         "proof."}}},
        Clash{.name = "ADutyAndABanOfOneFile",
              .rules = {{"a", "An agent must push a branch."},
                        {"a", "An agent must not push a branch."}}}),
    bedrock::CaseName());

struct Among {
  std::string name;
  std::vector<Said> rules;
  Finding::Kind kind;
  std::vector<Said> found;
};

class AmongTest : public testing::TestWithParam<Among> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(AmongTest, FindsOnlyWhatIsWrong) {
  ASSERT_OK_AND_ASSIGN(std::vector<Finding> findings,
                       ContradictionsOf(GetParam().rules));
  EXPECT_THAT(findings,
              ElementsAre(AllOf(
                  Field(&Finding::kind, GetParam().kind),
                  Field(&Finding::rules,
                        ElementsAreArray(Cited(GetParam().found))))));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    RuleLogicTest, AmongTest,
    testing::Values(
        // The ban of one file takes nobody out of a duty that says nothing of
        // what is banned.
        Among{.name = "ABanOfAnObjectTakesNobodyOutOfADutyWithNone",
              .rules = {{"a", "An author must approve."},
                        {"a", "A `Status` author must not approve a test."},
                        {"b", "A `Status` author must not approve."}},
              .kind = Finding::Kind::kContradiction,
              .found = {{"a", "An author must approve."},
                        {"b", "A `Status` author must not approve."}}},
        Among{.name = "ABanOfAStateTakesNobodyOutOfADutyWithout",
              .rules = {{"a", "An author must write a test."},
                        {"a",
                         "A `Status` author must not write a test possible."},
                        {"b", "A `Status` author must not write a test."}},
              .kind = Finding::Kind::kContradiction,
              .found = {{"a", "An author must write a test."},
                        {"b", "A `Status` author must not write a test."}}},
        Among{.name = "ABanWithAPhraseTakesNobodyOutOfADutyWithout",
              .rules = {{"a", "An author must write a test."},
                        {"a",
                         "A `Status` author must not write a test with a "
                         "gate."},
                        {"b", "A `Status` author must not write a test."}},
              .kind = Finding::Kind::kContradiction,
              .found = {{"a", "An author must write a test."},
                        {"b", "A `Status` author must not write a test."}}},
        Among{.name = "ADutyWithNoObjectIsNoExceptionToABanOfOne",
              .rules = {{"a", "An agent must not push a branch."},
                        {"a", "An agent must push."},
                        {"b", "An agent may push a branch."}},
              .kind = Finding::Kind::kUnusable,
              .found = {{"b", "An agent may push a branch."},
                        {"a", "An agent must not push a branch."}}},
        Among{.name = "APermissionWhereNothingCanBeIsNotReported",
              .rules = {{"a", "An agent must run a test."},
                        {"b", "An agent must not run a test."},
                        {"c", "An agent may push a branch."}},
              .kind = Finding::Kind::kContradiction,
              .found = {{"a", "An agent must run a test."},
                        {"b", "An agent must not run a test."}}},
        // What is wrong with the gate is so without the condition.
        Among{.name = "AConditionOfAThingThatTheRulesContradictIsNotReported",
              .rules = {{"a", "A gate must run a test."},
                        {"b", "A gate must not run a test."},
                        {"c",
                         "When a gate does not push a branch, an agent may "
                         "write a document."}},
              .kind = Finding::Kind::kContradiction,
              .found = {{"a", "A gate must run a test."},
                        {"b", "A gate must not run a test."}}},
        Among{.name = "TheConditionOfAnOnlyThatIsForbidden",
              .rules = {{"a",
                         "When an agent pushes a branch, only a reviewer may "
                         "approve a change."},
                        {"b", "An agent must not push a branch."},
                        {"c", "An author must approve a change."}},
              .kind = Finding::Kind::kForbiddenCondition,
              .found = {{"a",
                         "When an agent pushes a branch, only a reviewer may "
                         "approve a change."},
                        {"b", "An agent must not push a branch."}}},
        Among{.name = "APermissionThatNobodyCanUse",
              .rules = {{"a", "An agent may push a branch."},
                        {"b", "An agent must not push a branch."}},
              .kind = Finding::Kind::kUnusable,
              .found = {{"a", "An agent may push a branch."},
                        {"b", "An agent must not push a branch."}}},
        Among{.name = "TheConditionOfADutyThatIsForbidden",
              .rules = {{"a", "When an agent pushes a branch, the agent must run a test."},
                        {"b", "An agent must not push a branch."}},
              .kind = Finding::Kind::kForbiddenCondition,
              .found = {{"a", "When an agent pushes a branch, the agent must run a test."},
                        {"b", "An agent must not push a branch."}}},
        Among{.name = "TheConditionOfAPermissionThatIsForbidden",
              .rules = {{"a", "When an agent pushes a branch, the agent may run a test."},
                        {"b", "An agent must not push a branch."}},
              .kind = Finding::Kind::kForbiddenCondition,
              .found = {{"a", "When an agent pushes a branch, the agent may run a test."},
                        {"b", "An agent must not push a branch."}}},
        Among{.name = "TheConditionOfABanThatIsForbidden",
              .rules = {{"a", "When an agent pushes a branch, the agent must not run a test."},
                        {"b", "An agent must not push a branch."}},
              .kind = Finding::Kind::kForbiddenCondition,
              .found = {{"a", "When an agent pushes a branch, the agent must not run a test."},
                        {"b", "An agent must not push a branch."}}},
        Among{.name = "TheConditionOfADutyWithOnlyThatIsForbidden",
              .rules = {{"a", "When an agent pushes a branch, the agent must run a test only with a tool."},
                        {"b", "An agent must not push a branch."}},
              .kind = Finding::Kind::kForbiddenCondition,
              .found = {{"a", "When an agent pushes a branch, the agent must run a test only with a tool."},
                        {"b", "An agent must not push a branch."}}},
        Among{.name = "TheConditionOfADutyThatADutyForbids",
              .rules = {{"a", "When an agent does not run a test, the agent must push a branch."},
                        {"b", "An agent must run a test."}},
              .kind = Finding::Kind::kForbiddenCondition,
              .found = {{"a", "When an agent does not run a test, the agent must push a branch."},
                        {"b", "An agent must run a test."}}},
        Among{.name = "TheConditionOfAPermissionThatADutyForbids",
              .rules = {{"a", "When an agent does not run a test, the agent may push a branch."},
                        {"b", "An agent must run a test."}},
              .kind = Finding::Kind::kForbiddenCondition,
              .found = {{"a", "When an agent does not run a test, the agent may push a branch."},
                        {"b", "An agent must run a test."}}},
        Among{.name = "TheConditionOfABanThatADutyForbids",
              .rules = {{"a", "When an agent does not run a test, the agent must not push a branch."},
                        {"b", "An agent must run a test."}},
              .kind = Finding::Kind::kForbiddenCondition,
              .found = {{"a", "When an agent does not run a test, the agent must not push a branch."},
                        {"b", "An agent must run a test."}}}),
    bedrock::CaseName());

// The last two rules clash by themselves too: the chain is the one that only
// an author who fixes a bug meets.
TEST(RuleLogicTest, FollowsADutyThroughTheDutiesThatItSetsOff) {
  std::vector<Said> chain = {
      A("When an author fixes a bug, the author must write a test."),
      B("When an author writes a test, the author must run a tool."),
      C("An author must not run a tool.")};
  ASSERT_OK_AND_ASSIGN(std::vector<Finding> findings, ContradictionsOf(chain));
  EXPECT_THAT(findings,
              Contains(IsFinding(Finding::Kind::kContradiction, chain)));
}

struct Peace {
  std::string name;
  std::vector<Said> rules;
};

class PeaceTest : public testing::TestWithParam<Peace> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PeaceTest, HasNoFinding) {
  EXPECT_THAT(ContradictionsOf(GetParam().rules),
              absl_testing::IsOkAndHolds(IsEmpty()));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    RuleLogicTest, PeaceTest,
    testing::Values(
        Peace{
            .name = "ConditionsOfHavingAndLacking",
            .rules = {{"a", "When a machine has KVM, an agent must run Bazel."},
                      {"b",
                       "When a machine lacks KVM, an agent must not run "
                       "Bazel."}}},
        Peace{.name = "ConditionsOfBeingAndNotBeing",
              .rules = {{"a",
                         "When a proof is possible, an author must write the "
                         "proof."},
                        {"b",
                         "When a proof is not possible, an author must not "
                         "write a proof."}}},
        Peace{.name = "ADefinitionMakesOneThingBoth",
              .rules = {{"a",
                         "When an author changes code, the author must write a "
                         "failing test."},
                        {"b",
                         "When a proof is possible, an author must write the "
                         "proof instead of a test."},
                        {"c", "A failing proof is a failing test."}}},
        Peace{.name = "ADutyAndABanOnANarrowerThing",
              .rules = {{"a", "An author must write a test."},
                        {"b", "An author must not write a large test."}}},
        Peace{
            .name = "ANarrowerPermissionBesideItsBan",
            .rules = {{"a", "An agent must not push a branch."},
                      {"a", "When a gate fails, an agent may push a branch."}}},
        Peace{
            .name = "APermissionUnderAnotherConditionThanTheBan",
            .rules = {{"a",
                       "When a document fails, an agent must not push a "
                       "branch."},
                      {"b", "When a gate fails, an agent may push a branch."}}},
        // The word list says nothing of the two, and the rule that a tool is a
        // proof says they may be one.
        Peace{.name = "ADutyThatAThingBeSomethingElse",
              .rules = {{"a", "A tool must be a proof."}}},
        // A script test is code too, of which the first rule says nothing.
        Peace{.name = "ADutyThatANarrowerThingBeSomethingElse",
              .rules = {{"a", "A test must be a tool."},
                        {"b", "A script test must run Bazel."},
                        {"c", "Code must write a document."}}},
        Peace{.name = "AKindThatAThingFits",
              .rules = {{"a",
                         "When a code fits `consteval`, the code should be "
                         "`consteval`."}}},
        // The duty is of fewer than the ban, and one file names the other.
        Peace{.name = "ADutyWhoseFileNamesTheBansAsItsException",
              .rules = {{"a", "An author must not write a test."},
                        {"b", "A `Status` author must write a test.", {"a"}}}},
        Peace{.name = "ABanWhoseFileNamesTheDutysAsItsException",
              .rules = {{"a", "An author must not write a test.", {"b"}},
                        {"b", "A `Status` author must write a test."}}},
        Peace{.name = "ABanOnFewerOfTheSameFile",
              .rules = {{"a", "An author must write a test."},
                        {"a", "A `Status` author must not write a test."}}},
        Peace{.name = "APermissionToDoWhatIsNotToBeDoneInstead",
              .rules = {{"a",
                         "A document must approve a proof instead of a "
                         "change."},
                        {"a", "A document may approve a change of a tool."}}},
        Peace{.name = "ThingsOfTwoThings",
              .rules = {{"a", "A change of a machine must run a tool."},
                        {"b", "A change of a proof must not run a tool."}}},
        Peace{.name = "ThingsOverTwoThings",
              .rules = {{"a", "A change over a machine must run a tool."},
                        {"b", "A change over a proof must not run a tool."}}},
        Peace{.name = "AStateAndTheOneItNegates",
              .rules = {{"a",
                         "When a proof is possible, an author must write a "
                         "document."},
                        {"b",
                         "When a proof is impossible, an author must not write "
                         "a document."}}},
        Peace{.name = "AVerbAndTheOneItNegates",
              .rules = {{"a",
                         "When a test passes, an agent must push a branch."},
                        {"b",
                         "When a test fails, an agent must not push a "
                         "branch."}}},
        Peace{.name = "BeforeAndAfterTheSame",
              .rules = {{"a",
                         "Before an agent pushes a branch, the agent must run "
                         "a test."},
                        {"b",
                         "After an agent pushes a branch, the agent must not "
                         "run a test."}}},
        // It has no end, but each can be done.
        Peace{.name = "TwoDutiesThatEachFollowTheOther",
              .rules = {{"a",
                         "After an agent pushes a branch, the agent must run a "
                         "test."},
                        {"b",
                         "After an agent runs a test, the agent must push a "
                         "branch."}}},
        // The push that the run asks for may be the one it was before.
        Peace{.name = "ADutyBeforeWhatItAsksFor",
              .rules = {{"a",
                         "Before an agent pushes a branch, the agent must run "
                         "a test."},
                        {"b",
                         "When an agent runs a test, the agent must push a "
                         "branch."}}},
        // A test that is not run in a tool waits for nothing.
        Peace{.name = "ARingOfDutiesWithAWayOut",
              .rules = {{"a",
                         "Before an agent pushes a branch, the agent must run "
                         "a test."},
                        {"b",
                         "Before an agent runs a test in a tool, the agent "
                         "must push a branch."},
                        // None of these is of the ring: one leads to it, one
                        // from it, and no agent is a gate. The last two wait
                        // for no act.
                        {"c",
                         "Before an agent deletes a tool, the agent must push "
                         "a branch."},
                        {"d",
                         "Before an agent runs a test, the agent must write a "
                         "document."},
                        {"e",
                         "Before a gate pushes a branch, an agent must approve "
                         "a change."},
                        {"f",
                         "Before a machine lacks KVM, an agent must approve a "
                         "proof."},
                        {"g", "Before a bug, an agent must fix code."}}},
        // Whoever a duty is done to has duties too: were each another one, they
        // would be too many to ask about.
        Peace{.name = "ARingOfDutiesTowardsThoseWhoHaveThem",
              .rules = {{"a",
                         "Before an agent pushes an agent, an author must run "
                         "an author."},
                        {"b",
                         "Before an agent runs an agent, an author must write "
                         "an author."},
                        {"c",
                         "Before an agent writes an agent, an author must "
                         "delete an author."},
                        {"d",
                         "Before an agent deletes an agent, the agent must "
                         "change an author."},
                        {"e",
                         "Before an agent changes an agent, the agent must "
                         "approve an author."},
                        {"f",
                         "Before an agent approves an agent in a tool, the "
                         "agent must push an author."}}},
        Peace{.name = "BeforeAThingIsSoAndBeforeItIsNot",
              .rules = {{"a",
                         "Before a machine has KVM, an agent must push a "
                         "branch."},
                        {"b",
                         "Before a machine lacks KVM, an agent must not push a "
                         "branch."}}},
        Peace{.name = "AConditionThatCannotBe",
              .rules = {{"a",
                         "When a proof is possible and impossible, an agent "
                         "must push a branch."},
                        {"b", "An agent must not push a branch."}}},
        // What is done before the one may be done after the other.
        Peace{.name = "BeforeEachOfTwoStates",
              .rules = {{"a",
                         "Before a test is durable, an agent must push a "
                         "branch."},
                        {"b",
                         "Before a test is atomic, an agent must not push a "
                         "branch."}}},
        Peace{.name = "BeforeTheSameActInEachOfTwoPlaces",
              .rules = {{"a",
                         "Before an agent runs a test in a tool, an author "
                         "must push a branch."},
                        {"b",
                         "Before an agent runs a test in a gate, an author "
                         "must not push a branch."}}},
        Peace{.name = "ADutyOfOneFileThatDeniesMore",
              .rules = {{"a",
                         "When an author does not delete a branch, an agent "
                         "must push a main."},
                        {"a",
                         "When an author does not remove a branch, an agent "
                         "must not push a branch."}}},
        // The exception needs not what the `only` limits.
        Peace{.name = "AnExceptionToAnOnly",
              .rules = {{"a", "An author must write a test only with a tool."},
                        {"a", "A `Status` author must write a test."},
                        {"b",
                         "A `Status` author must not write a test with a "
                         "tool."}}},
        Peace{.name = "AnExceptionThatIsNarrowerInItsPhrase",
              .rules = {{"a", "An agent must not run a tool in a test."},
                        {"a",
                         "A `Status` agent must run a tool in a failing "
                         "test."}}},
        Peace{.name = "AnExceptionUnderTheConditionOfItsBan",
              .rules = {{"a",
                         "When a gate fails, an agent must not push a branch."},
                        {"a",
                         "When a gate fails, an agent must push a main."}}},
        Peace{.name = "ABanWithOnlyAsksForNoSuchThing",
              .rules = {{"a",
                         "An agent must not push a branch only with a tool."},
                        {"b", "An agent must push a branch."}}},
        // A qualified noun is not the one that the condition named.
        Peace{.name = "AThingThatIsNotTheOneOfTheCondition",
              .rules = {{"a",
                         "When an author writes a test that fails, the author "
                         "must delete the test of a gate."},
                        {"b",
                         "When an author writes a test that fails, the author "
                         "must not delete a test that fails."}}},
        Peace{.name = "ADutyOfOneWhoOnlyMay",
              .rules = {{"a", "Only a reviewer may approve a change."},
                        {"b", "A reviewer must approve a change."}}},
        Peace{.name = "ADefinitionOfAQualifiedThing",
              .rules = {{"a", "A test of a gate is a proof."},
                        {"b", "An author must write a test."},
                        {"c", "An author must not write a proof."}}},
        Peace{.name = "ADefinitionThatAThingIsNotWhatNoRuleHasItBe",
              .rules = {{"a", "A proof must be a `Status`."},
                        {"b", "A `Status` is not a `Backing`."}}},
        Peace{.name = "RulesAboutUnrelatedThings",
              .rules = {{"a", "An author must write a test."},
                        {"b", "A reviewer must not delete a branch."}}}),
    bedrock::CaseName());

absl::StatusOr<std::vector<Finding>> RedundanciesOf(
    const std::vector<Said> &said) {
  ASSIGN_OR_RETURN(Rules parsed, Parsed(said));
  RuleSolver solver(Z3_PATH);
  RuleLogic logic(parsed.rules, parsed.words, solver, kThreads);
  return logic.Redundancies();
}

struct Follows {
  std::string name;
  std::vector<Said> rules;
  // The one that follows, and then the others of why it does.
  std::vector<Said> found;
};

class FollowsTest : public testing::TestWithParam<Follows> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(FollowsTest, FindsTheOneThatFollows) {
  ASSERT_OK_AND_ASSIGN(std::vector<Finding> found,
                       RedundanciesOf(GetParam().rules));
  EXPECT_THAT(found, ElementsAre(IsFinding(Finding::Kind::kFollows,
                                           GetParam().found)));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    RuleLogicTest, FollowsTest,
    testing::Values(
        Follows{.name = "ARuleThatFollowsThroughTwoOthers",
.rules = {{"a", "When an agent pushes a branch, the agent must run a test."}, {"b", "When an agent runs a test, the agent must write a document."}, {"c", "When an agent pushes a branch, the agent must write a document."}},
.found = {{"c", "When an agent pushes a branch, the agent must write a document."}, {"a", "When an agent pushes a branch, the agent must run a test."}, {"b", "When an agent runs a test, the agent must write a document."}}},
        // The broader one does not follow: no rule has anything done in its
        // scene.
        Follows{.name = "ARuleWithABroaderOne",
.rules = {{"a", "When an agent pushes a branch, the agent must run a test."}, {"b", "When an agent runs a test, the agent must write a document."}, {"c", "An agent must write a document."}},
.found = {{"b", "When an agent runs a test, the agent must write a document."}, {"c", "An agent must write a document."}}},
        Follows{.name = "AnOnlyOfNoObject",
.rules = {{"a", "An author must not write."}, {"b", "An author must write only with a tool."}},
.found = {{"b", "An author must write only with a tool."}, {"a", "An author must not write."}}},
        Follows{.name = "AnOnlyBesideAPhrase",
.rules = {{"a", "An author must not write."}, {"b", "An author must write in a test only with a tool."}},
.found = {{"b", "An author must write in a test only with a tool."}, {"a", "An author must not write."}}},
        // `the test` is the one of the condition, and so is `each test`.
        Follows{.name = "EachOfWhatTheConditionNames",
.rules = {{"a", "When an agent writes a test, the agent must delete each test."}, {"b", "When an agent writes a test, the agent must delete the test."}},
.found = {{"a", "When an agent writes a test, the agent must delete each test."}, {"b", "When an agent writes a test, the agent must delete the test."}}}),
    bedrock::CaseName());

// The questions are answered in any order, by several threads.
TEST(RuleLogicTest, ReportsWhatItFindsInTheOrderOfTheRules) {
  std::vector<Said> first = {A("An author must remove a branch."),
                             B("An author must not delete a branch.")};
  std::vector<Said> second = {C("An agent must push a branch."),
                              C("An agent must not push a branch.")};
  EXPECT_THAT(
      ContradictionsOf({first[0], first[1], second[0], second[1]}),
      absl_testing::IsOkAndHolds(
          ElementsAre(IsFinding(Finding::Kind::kContradiction, first),
                      IsFinding(Finding::Kind::kContradiction, second))));
}

struct Judged {
  std::string name;
  Example example;
  std::vector<std::string> clauses;
  Verdict verdict;
  bool as_expected;
  // Those of the test, if there is none.
  std::vector<Said> rules{};
};

class JudgeTest : public testing::TestWithParam<Judged> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(JudgeTest, SaysWhatTheRulesSayOfTheLastClause) {
  std::vector<Said> rules = GetParam().rules;
  if (rules.empty()) {
    rules = {A("An agent must not push a main."),
             A("A test must not be a large test."),
             B("When an agent writes a change, the agent must run a test."),
             C("A tool must be a gate."), C("A branch is not a gate.")};
  }
  ASSERT_OK_AND_ASSIGN(Rules parsed, Parsed(rules));
  Example example = GetParam().example;
  for (const std::string &text : GetParam().clauses) {
    ASSERT_OK_AND_ASSIGN(RuleClause clause,
                         ParseRuleClause(text, parsed.words));
    example.clauses.push_back(clause);
  }
  RuleSolver solver(Z3_PATH);
  RuleLogic logic(parsed.rules, parsed.words, solver, kThreads);
  ASSERT_OK_AND_ASSIGN(ExampleResult result, logic.Judge(example));
  EXPECT_EQ(result.verdict, GetParam().verdict);
  EXPECT_EQ(result.as_expected, GetParam().as_expected);
  size_t citing = 1;
  if (result.verdict == Verdict::kAllowed) citing = 0;
  if (result.verdict == Verdict::kContradictory) citing = 2;
  EXPECT_THAT(result.rules, SizeIs(citing));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    RuleLogicTest, JudgeTest,
    testing::Values(Judged{.name = "Forbidden",
                           .example = {.verdict = Verdict::kForbidden,
                                       .clauses = {},
                                       .rule = "a"},
                           .clauses = {"An agent pushes a main."},
                           .verdict = Verdict::kForbidden,
                           .as_expected = true},
                    Judged{.name = "Allowed",
                           .example = {.verdict = Verdict::kAllowed,
                                       .clauses = {},
                                       .rule = ""},
                           .clauses = {"An agent pushes a branch."},
                           .verdict = Verdict::kAllowed,
                           .as_expected = true},
                    Judged{.name = "Required",
                           .example = {.verdict = Verdict::kRequired,
                                       .clauses = {},
                                       .rule = "b"},
                           .clauses = {"An agent writes a change.",
                                       "The agent runs a test."},
                           .verdict = Verdict::kRequired,
                           .as_expected = true},
                    Judged{.name = "NotDoingWhatIsRequiredIsForbidden",
                           .example = {.verdict = Verdict::kForbidden,
                                       .clauses = {},
                                       .rule = "b"},
                           .clauses = {"An agent writes a change.",
                                       "The agent does not run a test."},
                           .verdict = Verdict::kForbidden,
                           .as_expected = true},
                    Judged{.name = "AKindThatAThingMustNotBe",
                           .example = {.verdict = Verdict::kForbidden,
                                       .clauses = {},
                                       .rule = "a"},
                           .clauses = {"A test is a large test."},
                           .verdict = Verdict::kForbidden,
                           .as_expected = true},
                    Judged{.name = "DecidedByAnotherRuleThanNamed",
                           .example = {.verdict = Verdict::kForbidden,
                                       .clauses = {},
                                       .rule = "b"},
                           .clauses = {"An agent pushes a main."},
                           .verdict = Verdict::kForbidden,
                           .as_expected = false},
                    Judged{.name = "ADutyThatAThingBe",
                           .example = {.verdict = Verdict::kRequired,
                                       .clauses = {},
                                       .rule = "c"},
                           .clauses = {"A tool is a gate."},
                           .verdict = Verdict::kRequired,
                           .as_expected = true},
                    Judged{.name = "NotBeingWhatAThingMustBe",
                           .example = {.verdict = Verdict::kForbidden,
                                       .clauses = {},
                                       .rule = "c"},
                           .clauses = {"A tool is not a gate."},
                           .verdict = Verdict::kForbidden,
                           .as_expected = true},
                    Judged{.name = "EachObjectThatAndJoins",
                           .example = {.verdict = Verdict::kForbidden,
                                       .clauses = {},
                                       .rule = "a"},
                           .clauses = {"An agent pushes a branch and a main."},
                           .verdict = Verdict::kForbidden,
                           .as_expected = true},
                    Judged{.name = "TheFirstObjectThatOrJoins",
                           .example = {.verdict = Verdict::kAllowed,
                                       .clauses = {},
                                       .rule = ""},
                           .clauses = {"An agent pushes a branch or a main."},
                           .verdict = Verdict::kAllowed,
                           .as_expected = true},
                    // No rule has to decide what is allowed.
                    Judged{.name = "AllowedWhateverRuleIsNamed",
                           .example = {.verdict = Verdict::kAllowed,
                                       .clauses = {},
                                       .rule = "a"},
                           .clauses = {"A gate fails."},
                           .verdict = Verdict::kAllowed,
                           .as_expected = true},
        // A test of which nothing more is said is not a large one.
        Judged{.name = "AnActOfNoNarrowerThingThanTheExampleSays",
               .example = {.verdict = Verdict::kForbidden, .clauses = {}, .rule = "a"},
               .clauses = {"An author writes a test."},
               .verdict = Verdict::kForbidden,
               .as_expected = true,
               .rules = {{"a", "An author must not write a test."},
                         {"a", "An author may write a large test."}}},
        // Anything follows from a contradiction, so an act would else be
        // required by rules that have nothing to do with it.
        Judged{.name = "NothingWhereTheRulesContradictEachOther",
               .example = {.verdict = Verdict::kRequired, .clauses = {}, .rule = ""},
               .clauses = {"An agent pushes a main."},
               .verdict = Verdict::kContradictory,
               .as_expected = false,
               .rules = {{"a", "An agent must run a test."},
                         {"b", "An agent must not run a test."}}}),
    bedrock::CaseName());

struct Unjudged {
  std::string name;
  std::vector<std::string> clauses;
  // The verb of the last clause is taken out of it.
  bool no_verb;
  std::string why;
};

class UnjudgedTest : public testing::TestWithParam<Unjudged> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(UnjudgedTest, SaysWhyTheExampleIsNotJudged) {
  ASSERT_OK_AND_ASSIGN(Rules parsed, Parsed({A("An agent must run a test.")}));
  Example example;
  for (const std::string &text : GetParam().clauses) {
    ASSERT_OK_AND_ASSIGN(RuleClause clause,
                         ParseRuleClause(text, parsed.words));
    example.clauses.push_back(clause);
  }
  if (GetParam().no_verb) example.clauses.back().verb.clear();
  RuleSolver solver(Z3_PATH);
  RuleLogic logic(parsed.rules, parsed.words, solver, kThreads);
  EXPECT_THAT(logic.Judge(example),
              absl_testing::StatusIs(absl::StatusCode::kInvalidArgument,
                                     testing::HasSubstr(GetParam().why)));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    RuleLogicTest, UnjudgedTest,
    testing::Values(
        Unjudged{.name = "NoClause",
                 .clauses = {},
                 .no_verb = false,
                 .why = "no clause"},
        Unjudged{.name = "NoVerb",
                 .clauses = {"An agent fails."},
                 .no_verb = true,
                 .why = "no verb"},
        Unjudged{.name = "ADoubleDenialBeforeTheLast",
                 .clauses = {"A gate does not run no test.", "A gate fails."},
                 .no_verb = false,
                 .why = "denies twice"},
        Unjudged{.name = "ADoubleDenialLast",
                 .clauses = {"A gate does not run no test."},
                 .no_verb = false,
                 .why = "denies twice"},
        Unjudged{.name = "EitherState",
                 .clauses = {"A test is durable or atomic."},
                 .no_verb = false,
                 .why = "`or` joins more than objects"},
        // What cannot be is a fault of the example, not what the rules allow.
        Unjudged{.name = "WhatCannotBeBeforeTheLast",
                 .clauses = {"A branch is a test.", "An agent pushes a branch."},
                 .no_verb = false,
                 .why = "the clauses before the last say what cannot be"},
        Unjudged{.name = "WhatCannotBeLast",
                 .clauses = {"A branch is a test."},
                 .no_verb = false,
                 .why = "the last clause, or that it is not so, cannot be"}),
    bedrock::CaseName());

class AllCanBeSolver : public RuleSolver {
 public:
  AllCanBeSolver() : RuleSolver("") {}
  absl::StatusOr<SolverAnswer> Ask(const Question & /*question*/) override {
    return SolverAnswer{.possible = Possible::kYes, .clash = {}};
  }
};

// Each duty adds an act, so these are more than one scene may have. What is
// left out must not pass as an answer.
TEST(RuleLogicTest, DoesNotDecideASceneWithMoreActsThanItMayHave) {
  constexpr size_t kMany = 2 * kMostActs;
  std::vector<Said> said;
  said.reserve(kMany);
  for (size_t i = 0; i < kMany; ++i) {
    said.push_back(A(absl::StrCat("An agent must run a test with a `t", i,
                                  "` tool.")));
  }
  ASSERT_OK_AND_ASSIGN(Rules many, Parsed(said));
  AllCanBeSolver solver;
  RuleLogic logic(many.rules, many.words, solver, kThreads);
  ASSERT_OK_AND_ASSIGN(
      RuleClause clause,
      ParseRuleClause("An agent pushes a branch.", many.words));
  EXPECT_THAT(
      logic
          .Judge({.verdict = Verdict::kAllowed, .clauses = {clause}, .rule = ""})
          .status(),
      absl_testing::StatusIs(absl::StatusCode::kInternal));
}

TEST(RuleLogicTest, NamesADefinitionThatItDoesNotRead) {
  std::string text = "When a gate fails, a proof is a test.";
  ASSERT_OK_AND_ASSIGN(Rules parsed, Parsed({A(text)}));
  RuleSolver solver(Z3_PATH);
  RuleLogic logic(parsed.rules, parsed.words, solver, kThreads);
  EXPECT_THAT(logic.NotRead(),
              ElementsAre(absl::StrCat("a: ", text, ": INVALID_ARGUMENT: a "
                                       "sentence with `is` that is not `A is "
                                       "B`")));
}

// Z3, but for one question, counted from 0: `instead` is its answer.
class OneOffSolver : public RuleSolver {
 public:
  OneOffSolver(int off, absl::StatusOr<SolverAnswer> instead)
      : RuleSolver(Z3_PATH), off_(off), instead_(std::move(instead)) {}
  absl::StatusOr<SolverAnswer> Ask(const Question &question) override {
    if (asked_++ == off_) return instead_;
    return RuleSolver::Ask(question);
  }
  int asked() const { return asked_; }

 private:
  int off_;
  absl::StatusOr<SolverAnswer> instead_;
  int asked_ = 0;
};

// What is asked of the logic in the test below: each takes another path
// through its questions.
struct Asked {
  std::string name;
  std::vector<Said> rules;
  // The clauses of an example; empty asks for contradictions, or for
  // redundancies if `redundancies`.
  std::vector<std::string> clauses;
  bool redundancies;
};

// Nothing if each question had an answer: a verdict, or no finding that says
// that one had none.
absl::Status Answered(RuleLogic &logic, const Asked &asked,
                      const WordList &words) {
  if (!asked.clauses.empty()) {
    Example example;
    for (const std::string &text : asked.clauses) {
      ASSIGN_OR_RETURN(RuleClause clause, ParseRuleClause(text, words));
      example.clauses.push_back(clause);
    }
    return logic.Judge(example).status();
  }
  ASSIGN_OR_RETURN(std::vector<Finding> findings, asked.redundancies
                                                      ? logic.Redundancies()
                                                      : logic.Contradictions());
  for (const Finding &finding : findings) {
    if (finding.kind == Finding::Kind::kUndecided) {
      // The reader has to know which rules to look at.
      EXPECT_THAT(finding.rules, testing::Not(testing::IsEmpty()));
      return bedrock::InternalErrorBuilder() << finding.scene;
    }
  }
  return absl::OkStatus();
}

class TroubleTest : public testing::TestWithParam<Asked> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(TroubleTest, IsSaidWhicheverQuestionHasNoAnswer) {
  ASSERT_OK_AND_ASSIGN(Rules parsed, Parsed(GetParam().rules));
  for (const auto &[instead, code] :
       {std::pair<absl::StatusOr<SolverAnswer>, absl::StatusCode>{
            bedrock::NotFoundErrorBuilder() << "no Z3",
            absl::StatusCode::kNotFound},
        {SolverAnswer{.possible = Possible::kUnknown, .clash = {}},
         absl::StatusCode::kInternal}}) {
    for (int off = 0;; ++off) {
      OneOffSolver solver(off, instead);
      RuleLogic logic(parsed.rules, parsed.words, solver, 1);
      absl::Status answered = Answered(logic, GetParam(), parsed.words);
      if (solver.asked() <= off) break;
      EXPECT_THAT(answered, absl_testing::StatusIs(code)) << off;
    }
  }
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    RuleLogicTest, TroubleTest,
    testing::Values(
        Asked{.name = "Contradictions",
              .rules = {{"a",
                         "When an agent pushes a branch, the agent must run a "
                         "test."},
                        {"b", "An agent must not push a branch."},
                        {"c", "An agent may write a change."},
                        {"d", "An agent must not write a change."}},
              .clauses = {},
              .redundancies = false},
        Asked{.name = "Redundancies",
              .rules = {{"a", "An author must not write."},
                        {"b", "An author must write only with a tool."}},
              .clauses = {},
              .redundancies = true},
        Asked{.name = "AForbiddenAct",
              .rules = {{"a", "An agent must not push a main."}},
              .clauses = {"An agent pushes a main."},
              .redundancies = false},
        Asked{.name = "ARequiredAct",
              .rules = {{"a", "An agent must run a test."}},
              .clauses = {"An agent runs a test."},
              .redundancies = false},
        Asked{.name = "NotDoingWhatIsBanned",
              .rules = {{"a", "An agent must not push a main."}},
              .clauses = {"An agent does not push a main."},
              .redundancies = false}),
    bedrock::CaseName());

}  // namespace
}  // namespace groundrules
