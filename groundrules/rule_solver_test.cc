// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: crux-llvm starts no program, and the answers are
// those of Z3, a program. What is refused before Z3 starts is a std::string,
// whose code crux-llvm cannot run.
#include "groundrules/rule_solver.h"

#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

// With the real Z3: a question that holds together; a clash, which leaves the
// unrelated named fact and the unnamed fact out; and a formula that Z3 cannot
// read, which is refused with Z3's own message.
TEST(RuleSolverTest, AsksZ3WhetherTheAssertionsHoldTogether) {
  RuleSolver solver(Z3_PATH);
  ASSERT_OK_AND_ASSIGN(
      SolverAnswer held,
      solver.Ask({.atoms = {"a"}, .assertions = {{"is_a", "a"}}}));
  EXPECT_EQ(held.possible, Possible::kYes);
  EXPECT_THAT(held.clash, IsEmpty());

  EXPECT_THAT(
      solver.Ask({.atoms = {"a"}, .assertions = {{"bad", "(foo a)"}}}),
      StatusIs(absl::StatusCode::kInternal, HasSubstr("unknown constant foo")));

  ASSERT_OK_AND_ASSIGN(SolverAnswer answer,
                       solver.Ask({.atoms = {"a", "b", "c"},
                                   .assertions = {{"is_a", "a"},
                                                  {"", "b"},
                                                  {"unrelated", "c"},
                                                  {"not_a", "(not a)"}}}));
  EXPECT_EQ(answer.possible, Possible::kNo);
  EXPECT_THAT(answer.clash, ElementsAre("is_a", "not_a"));
}

TEST(RuleSolverTest, FindsTimesThatGoRound) {
  RuleSolver solver(Z3_PATH);
  ASSERT_OK_AND_ASSIGN(SolverAnswer answer,
                       solver.Ask({.atoms = {},
                                   .times = {"x", "y", "z"},
                                   .assertions = {{"first", "(< x y)"},
                                                  {"second", "(< y x)"},
                                                  {"other", "(< x z)"}}}));
  EXPECT_EQ(answer.possible, Possible::kNo);
  EXPECT_THAT(answer.clash, ElementsAre("first", "second"));
}

class BadNameTest : public testing::TestWithParam<std::string> {};

// The path of a program that does not exist shows that Z3 does not start: its
// start would be another error than InvalidArgument.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(BadNameTest, IsRefusedBeforeZ3StartsAsAnAtomOrAnAssertion) {
  RuleSolver solver("/nonexistent/z3");
  const std::string &name = GetParam();
  EXPECT_THAT(solver.Ask({.atoms = {name}, .assertions = {}}),
              StatusIs(absl::StatusCode::kInvalidArgument));
  EXPECT_THAT(solver.Ask({.atoms = {}, .times = {name}, .assertions = {}}),
              StatusIs(absl::StatusCode::kInvalidArgument));
  // An assertion with an empty name is an unnamed one.
  if (name.empty()) return;
  EXPECT_THAT(solver.Ask({.atoms = {}, .assertions = {{name, "true"}}}),
              StatusIs(absl::StatusCode::kInvalidArgument));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(RuleSolverTest, BadNameTest,
                         testing::Values("", "1a", "_a", "a-b", "a b", "a.b",
                                         "#a", "a(", "a;"));

// As for BadNameTest, a start of Z3 would be another error.
TEST(RuleSolverTest, RefusesANameUsedTwiceBeforeZ3Starts) {
  RuleSolver solver("/nonexistent/z3");
  EXPECT_THAT(solver.Ask({.atoms = {"a", "a"}, .assertions = {}}),
              StatusIs(absl::StatusCode::kInvalidArgument));
  EXPECT_THAT(solver.Ask({.atoms = {"a"}, .assertions = {{"a", "a"}}}),
              StatusIs(absl::StatusCode::kInvalidArgument));
  EXPECT_THAT(
      solver.Ask({.atoms = {}, .assertions = {{"x", "true"}, {"x", "false"}}}),
      StatusIs(absl::StatusCode::kInvalidArgument));
}

// What the fake Z3 prints is what the formula has between `<<<` and `>>>`.
Question Printing(const std::string &output) {
  return {.atoms = {"a"}, .assertions = {{.name = "is_a",
                          .formula = "<<<" + output + ">>>"}}};
}

// What Z3 prints for the core when there is none.
constexpr char kNoCore[] =
    "(error \"line 5 column 10: unsat core is not available\")\n";

// A real Z3 says unknown only after many steps.
TEST(RuleSolverTest, AnswersUnknownWhenZ3DoesNotKnow) {
  RuleSolver solver(FAKE_Z3_PATH);
  ASSERT_OK_AND_ASSIGN(
      SolverAnswer answer,
      solver.Ask(Printing(std::string("unknown\n") + kNoCore)));
  EXPECT_EQ(answer.possible, Possible::kUnknown);
  EXPECT_THAT(answer.clash, IsEmpty());
}

struct Output {
  std::string_view name;
  std::string_view text;
};

class RefusedOutputTest : public testing::TestWithParam<Output> {};

// Taking any of these for an answer could hide a contradiction.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RefusedOutputTest, IsRefused) {
  RuleSolver solver(FAKE_Z3_PATH);
  EXPECT_THAT(solver.Ask(Printing(std::string(GetParam().text))),
              StatusIs(absl::StatusCode::kInternal, HasSubstr("Z3 says:")));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, RefusedOutputTest,
    testing::Values(
        Output{"AnAnswerAlone", "unsat\n"},
        Output{"AThirdLine", "unsat\n(is_a)\nsat\n"},
        Output{"NoAnswer", "maybe\n(is_a)\n"},
        Output{"SatWithACore", "sat\n(is_a)\n"},
        Output{"SatWithAnotherError",
               "sat\n(error \"line 5 column 10: out of memory\")\n"},
        Output{"ACoreThatDoesNotOpen", "unsat\nis_a)\n"},
        Output{"ACoreThatDoesNotClose", "unsat\n(is_a\n"},
        Output{"ACoreThatNamesNoAssertion", "unsat\n(is_a other)\n"}),
    bedrock::CaseName());

}  // namespace
}  // namespace groundrules
