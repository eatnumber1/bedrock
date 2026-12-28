// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/test_similarity/case_runs.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/environment.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/test_similarity/sample.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::Key;

// BUILD.bazel says where the programs are.
absl::StatusOr<CaseSetting> Setting() {
  ASSIGN_OR_RETURN(auto environment, ReadEnvironment());
  std::string scratch = absl::StrCat(
      ::testing::TempDir(), "/",
      ::testing::UnitTest::GetInstance()->current_test_info()->name());
  RETURN_IF_ERROR(MakeDirectory(scratch));
  return CaseSetting{.program = environment["SAMPLE_CASES"],
                     .llvm_profdata = environment["LLVM_PROFDATA_PROGRAM"],
                     .llvm_cov = environment["LLVM_COV_PROGRAM"],
                     .scratch = scratch,
                     .jobs = 2};
}

std::vector<std::string> Prefixes() {
  return {"tools/test_similarity/sample.h"};
}

TEST(SumToTest, AddsUp) { EXPECT_EQ(SumTo(3), 6); }

TEST(ParseCaseListTest, HasTheCasesAndNotTheDisabledOnes) {
  EXPECT_THAT(ParseCaseList("Running main() from gmock_main.cc\n"
                            "  Not a case\n"
                            "ATest.\n"
                            "  One\n"
                            "  DISABLED_Two\n"
                            "DISABLED_BTest.\n"
                            "  One\n"
                            "In/CTest.\n"
                            "  One/0  # GetParam() = 5\n"
                            "DTest/0.  # TypeParam = int\n"
                            "  One\n"),
              ElementsAre("ATest.One", "In/CTest.One/0", "DTest/0.One"));
}

TEST(RunCasesTest, SaysHowOftenEachCaseRanEachLine) {
  ASSERT_OK_AND_ASSIGN(CaseSetting setting, Setting());
  ASSERT_OK_AND_ASSIGN(CaseRuns runs,
                       RunCases(setting, Prefixes(), /*least=*/1));
  EXPECT_THAT(runs.failed, ElementsAre("SampleTest.Dies", "SampleTest.Fails"));
  ASSERT_THAT(
      runs.reached,
      ElementsAre(Key("SampleTest.FindsNoFileOfFour"), Key("SampleTest.Four"),
                  Key("SampleTest.Three"), Key("SampleTest.ThreeAgain")));
  EXPECT_EQ(runs.reached["SampleTest.Three"],
            runs.reached["SampleTest.ThreeAgain"]);
  EXPECT_NE(runs.reached["SampleTest.Three"], runs.reached["SampleTest.Four"]);
}

TEST(RunCasesTest, LeavesOutACaseThatRanLittle) {
  ASSERT_OK_AND_ASSIGN(CaseSetting setting, Setting());
  ASSERT_OK_AND_ASSIGN(CaseRuns runs,
                       RunCases(setting, Prefixes(), /*least=*/1000));
  EXPECT_THAT(runs.reached, ElementsAre());
}

// The sample in the place of each tool: it fails, for one of its cases does.
TEST(RunCasesTest, AToolThatFailsIsAnError) {
  ASSERT_OK_AND_ASSIGN(CaseSetting setting, Setting());
  auto run = [&](CaseSetting changed, std::string_view directory) {
    changed.scratch = absl::StrCat(setting.scratch, "/", directory);
    EXPECT_THAT(MakeDirectory(changed.scratch), IsOk());
    return RunCases(changed, Prefixes(), /*least=*/1).status();
  };
  CaseSetting changed = setting;
  changed.llvm_profdata = setting.program;
  EXPECT_THAT(run(changed, "profdata"), StatusIs(absl::StatusCode::kInternal));
  changed = setting;
  changed.llvm_cov = setting.program;
  EXPECT_THAT(run(changed, "cov"), StatusIs(absl::StatusCode::kInternal));
  // The directory of the first case is there already.
  EXPECT_THAT(MakeDirectory(absl::StrCat(setting.scratch, "/0")), IsOk());
  EXPECT_THAT(RunCases(setting, Prefixes(), /*least=*/1),
              StatusIs(absl::StatusCode::kAlreadyExists));
}

TEST(RunCasesTest, AProgramThatCannotRunIsAnError) {
  ASSERT_OK_AND_ASSIGN(CaseSetting setting, Setting());
  setting.program = "/nonexistent";
  EXPECT_THAT(RunCases(setting, Prefixes(), /*least=*/1),
              StatusIs(absl::StatusCode::kInternal, HasSubstr("nonexistent")));
}

}  // namespace
}  // namespace bedrock
