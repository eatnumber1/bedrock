// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/left_out.h"

#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Pair;

TEST(ParseLeftOutTest, ReadsEachRuleAndItsReason) {
  EXPECT_THAT(ParseLeftOut("style/b: We have none: it is new.\nstyle/a: No.\n"),
              IsOkAndHolds(ElementsAre(
                  Pair("docs/rules/style/a.md", "No."),
                  Pair("docs/rules/style/b.md", "We have none: it is new."))));
  EXPECT_THAT(ParseLeftOut("\n"), IsOkAndHolds(IsEmpty()));
}

TEST(ParseLeftOutTest, RefusesALineWithoutARuleOrAReason) {
  for (std::string_view line :
       {"style/a", "style/a:", "style/a: ", ": Why.", "Why"}) {
    EXPECT_THAT(ParseLeftOut(line), StatusIs(absl::StatusCode::kInvalidArgument,
                                             HasSubstr("is not RULE: REASON")))
        << line;
  }
}

}  // namespace
}  // namespace groundrules
