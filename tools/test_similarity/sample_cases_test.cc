// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The test program that case_runs_test measures. Not a test of its own: two of
// its cases fail on purpose.
#include <csignal>
#include <string>

#include "absl/strings/str_cat.h"
#include "bedrock/whole_file.h"
#include "gtest/gtest.h"
#include "tools/test_similarity/sample.h"

namespace bedrock {
namespace {

TEST(SampleTest, Three) { EXPECT_EQ(SumTo(3), 6); }
TEST(SampleTest, ThreeAgain) { EXPECT_GT(SumTo(3), 5); }
TEST(SampleTest, Dies) { EXPECT_EQ(std::raise(SIGTERM), 0); }
TEST(SampleTest, Fails) { EXPECT_EQ(SumTo(1), 0); }
TEST(SampleTest, DISABLED_NotRun) { EXPECT_EQ(SumTo(1), 0); }

std::string File() { return absl::StrCat(::testing::TempDir(), "/file"); }

TEST(SampleTest, Four) {
  EXPECT_TRUE(WriteStringToFile(File(), "").ok());
  EXPECT_EQ(SumTo(4), 10);
}

// The directory is the case's own.
TEST(SampleTest, FindsNoFileOfFour) {
  EXPECT_FALSE(ReadFileToString(File()).ok());
  EXPECT_EQ(SumTo(5), 15);
}

}  // namespace
}  // namespace bedrock
