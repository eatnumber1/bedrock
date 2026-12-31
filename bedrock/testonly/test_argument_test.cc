// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/test_argument.h"

#include <string>

#include "absl/strings/str_cat.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest-spi.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::IsEmpty;

// No proof, and none tried: the kernel gives the arguments in a file.
TEST(TestArgumentTest, ItsTargetGivesTheValues) {
  EXPECT_EQ(TestArgument("words"), "two words=2");
  EXPECT_THAT(TestArgument("nothing"), IsEmpty());
  ASSERT_OK_AND_ASSIGN(std::string here, syscalls::getcwd());
  EXPECT_EQ(TestArgumentPath("relative"), absl::StrCat(here, "/a/b"));
  EXPECT_EQ(TestArgumentPath("absolute"), "/a/b");
}

// No proof, and none tried: gtest records the failure.
TEST(TestArgumentTest, OneThatTheTargetDoesNotGiveFailsTheTest) {
  std::string value = "x";
  EXPECT_NONFATAL_FAILURE(value = TestArgumentPath("word"),
                          "the test has no argument --word=");
  EXPECT_THAT(value, IsEmpty());
}

}  // namespace
}  // namespace bedrock
