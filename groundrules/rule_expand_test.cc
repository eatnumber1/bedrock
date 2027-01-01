// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: a pattern is std::string code that crux-llvm
// cannot run.
#include "groundrules/rule_expand.h"

#include <string>

#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "groundrules/rule_language.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::ElementsAre;
using ::testing::Field;

// What an act is not is no phrase that it must have.
TEST(ExpandTest, KeepsInsteadOfOutOfThePatternOfAClause) {
  ASSERT_OK_AND_ASSIGN(
      WordList words,
      WordList::Parse("term agent\nterm proof\nterm test\nterm tool\n"
                      "verb run runs\n"));
  ASSERT_OK_AND_ASSIGN(
      RuleClause clause,
      ParseRuleClause(
          "An agent runs a tool in a test instead of a proof.", words));
  EXPECT_THAT(PatternOf(clause).phrases,
              ElementsAre(Field(&RulePhrase::text, "in a test")));
}

}  // namespace
}  // namespace groundrules
