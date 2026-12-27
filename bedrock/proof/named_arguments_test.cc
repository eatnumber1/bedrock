// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/named_arguments.h"

#include <string>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;

absl::StatusOr<NamedArguments> Parse(
    const std::vector<std::string> &arguments) {
  return ParseNamedArguments(arguments, {"in", "out"});
}

TEST(NamedArgumentsTest, TheRestComesAfterTheNames) {
  ASSERT_OK_AND_ASSIGN(NamedArguments parsed,
                       Parse({"--in=a=b", "call @f(", "--out=c"}));
  EXPECT_EQ(parsed.Get("in"), "a=b");
  EXPECT_EQ(parsed.Get("out"), "");
  EXPECT_THAT(parsed.rest, ElementsAre("call @f(", "--out=c"));
}

TEST(NamedArgumentsTest, TwoDashesEndTheNames) {
  ASSERT_OK_AND_ASSIGN(NamedArguments parsed,
                       Parse({"--out=c", "--", "--solver=z3"}));
  EXPECT_EQ(parsed.Get("out"), "c");
  EXPECT_THAT(parsed.rest, ElementsAre("--solver=z3"));
}

TEST(NamedArgumentsTest, AnUnknownNameIsRefused) {
  EXPECT_THAT(Parse({"--inn=a"}), StatusIs(absl::StatusCode::kInvalidArgument,
                                           HasSubstr("--inn=")));
}

}  // namespace
}  // namespace bedrock
