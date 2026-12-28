// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tests and not proofs, for the reason that test_cases_test.cc gives.
#include "checks/test_case_checks.h"

#include "gmock/gmock.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::EndsWith;
using ::testing::StartsWith;

TEST(TestCaseChecks, RefuseEachCaseThatIsLikeAnEarlierOne) {
  constexpr char kText[] =
      "TEST(S, A) { a = f(1); EXPECT_TRUE(a.b); }\n"
      "TEST(S, B) { a = f(1); EXPECT_TRUE(a.b); }\n"
      "TEST(S, C) { a = f(2); EXPECT_TRUE(a.b); }\n"
      "TEST(S, D) { a = f(1); EXPECT_TRUE(a.c); }\n";
  auto ends = EndsWith("; see docs/rules/style/test-each-behaviour-one-way.md");
  EXPECT_THAT(TextsOfRealRules(DuplicateTests("a_test.cc", kText)),
              ElementsAre(AllOf(StartsWith("a_test.cc:2: the test S.B has the "
                                           "same body as S.A (line 1); fix: "),
                                ends)));
  EXPECT_THAT(
      TextsOfRealRules(VariantTests("a_test.cc", kText)),
      ElementsAre(AllOf(StartsWith("a_test.cc:3: the test S.C differs only in "
                                   "its values from S.A (line 1); fix: "),
                        ends)));
  EXPECT_THAT(TextsOfRealRules(NeighbourTests("a_test.cc", kText)),
              ElementsAre(AllOf(StartsWith("a_test.cc:4: the test S.D only "
                                           "expects other things of what is "
                                           "done in S.A (line 1); fix: "),
                                EndsWith("; see docs/rules/style/"
                                         "share-expensive-setup.md"))));
}

}  // namespace
}  // namespace groundrules
