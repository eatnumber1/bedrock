// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The rule files, whose paths are the arguments, against the names of the
// checks: a rule that says `mechanized: groundrules:NAME` has that check.
#include "checks/check_names.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/strings/strip.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "groundrules/rule_file.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::Contains;
using ::testing::IsEmpty;
using ::testing::Not;

std::vector<std::string> &RulePaths() {
  static absl::NoDestructor<std::vector<std::string>> paths;
  return *paths;
}

TEST(CheckNames, HasEachCheckThatARuleNames) {
  std::vector<std::string_view> checks = CheckNames();
  std::vector<std::string> named;
  for (const std::string &path : RulePaths()) {
    ASSERT_OK_AND_ASSIGN(std::string text, bedrock::ReadFileToString(path));
    ASSERT_OK_AND_ASSIGN(RuleFile rule, ParseRuleFile(text));
    for (std::string_view check : rule.lists["mechanized"]) {
      if (!absl::ConsumePrefix(&check, "groundrules:")) continue;
      named.emplace_back(check);
      EXPECT_THAT(checks, Contains(check)) << path;
    }
  }
  EXPECT_THAT(named, Not(IsEmpty()));
}

}  // namespace
}  // namespace groundrules

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  testing::InitGoogleTest(&argc, argv);
  for (std::string_view path :
       bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1)) {
    groundrules::RulePaths().emplace_back(path);
  }
  return RUN_ALL_TESTS();
}
