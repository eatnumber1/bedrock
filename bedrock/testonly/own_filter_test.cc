// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: these cases run this gtest binary again, with
// GTEST_FILTER and --gtest_filter, sharding, --gtest_list_tests and
// --gtest_repeat, none of which crux-llvm can model or execute.
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace dcfs {
namespace {

using testing::HasSubstr;
using testing::Not;

// Cases this binary's second run chooses among. Each passes here too.
TEST(InnerRun, Passes) { EXPECT_TRUE(true); }
TEST(InnerRun, Also) { EXPECT_FALSE(false); }
TEST(InnerRun, Dropped) { EXPECT_EQ(1, 1); }
TEST(InnerRun, Kept) { EXPECT_NE(1, 0); }
TEST(InnerRun, ByTheServer) { EXPECT_STREQ("a", "a"); }
TEST(InnerRun, DISABLED_Off) { EXPECT_STRNE("a", "b"); }

class InnerSlashTest : public testing::TestWithParam<NamedInput<int>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(InnerSlashTest, Named) {}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(Cases, InnerSlashTest,
                         testing::Values(NamedInput<int>{"HasSlash", 1}),
                         bedrock::CaseName());

struct Child {
  bool ok = false;
  std::string output;
};

// This binary again, with `flags`, and `environment` added to its own.
Child RunSelf(std::vector<std::string> flags,
              std::vector<std::pair<std::string, std::string>> environment) {
  std::vector<std::string> argv = {"own_filter_test"};
  argv.insert(argv.end(), flags.begin(), flags.end());
  absl::StatusOr<ProgramRun> run = RunProgram(
      "/proc/self/exe", argv, Capture::kOutput, {.environment = environment});
  if (!run.ok()) {
    ADD_FAILURE() << "cannot run this binary again: " << run.status();
    return {};
  }
  return {.ok = run->wait_status == 0, .output = run->output};
}

bool Ran(const Child &run, std::string_view name) {
  return run.output.find(absl::StrCat("[       OK ] ", name)) !=
         std::string::npos;
}

TEST(OwnFilterRun, AnEnvironmentFilterAloneRunsItsCase) {
  Child run = RunSelf({}, {{"GTEST_FILTER", "InnerRun.Passes"}});
  EXPECT_TRUE(run.ok) << run.output;
  EXPECT_TRUE(Ran(run, "InnerRun.Passes")) << run.output;
  EXPECT_FALSE(Ran(run, "InnerRun.Also")) << run.output;
}

TEST(OwnFilterRun, ATargetsOwnFilterAloneRunsItsCases) {
  Child run = RunSelf({"--gtest_filter=InnerRun.Also"}, {});
  EXPECT_TRUE(run.ok) << run.output;
  EXPECT_TRUE(Ran(run, "InnerRun.Also")) << run.output;
  EXPECT_FALSE(Ran(run, "InnerRun.Passes")) << run.output;
}

struct BothFilters {
  std::string_view name;
  std::string_view env;
  std::string_view target;
  std::string_view ran;
  std::string_view skipped;
};

class OwnFilterBothTest : public testing::TestWithParam<BothFilters> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(OwnFilterBothTest, RunsOnlyTheCasesThatMatchBoth) {
  BothFilters param = GetParam();
  Child run = RunSelf({absl::StrCat("--gtest_filter=", param.target)},
                      {{"GTEST_FILTER", std::string(param.env)}});
  EXPECT_TRUE(run.ok) << run.output;
  EXPECT_TRUE(Ran(run, param.ran)) << run.output;
  EXPECT_FALSE(Ran(run, param.skipped)) << run.output;
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, OwnFilterBothTest,
    testing::Values(
        BothFilters{"PositiveOnTheEnvironment", "InnerRun.Passes", "InnerRun.*",
                    "InnerRun.Passes", "InnerRun.Also"},
        BothFilters{"PositiveOnTheTarget", "InnerRun.*", "InnerRun.Also",
                    "InnerRun.Also", "InnerRun.Passes"},
        BothFilters{"NegativeOnTheEnvironment", "InnerRun.*-InnerRun.Dropped",
                    "InnerRun.*", "InnerRun.Kept", "InnerRun.Dropped"},
        BothFilters{"NegativeOnTheTarget", "InnerRun.*",
                    "InnerRun.*-InnerRun.Dropped", "InnerRun.Kept",
                    "InnerRun.Dropped"},
        BothFilters{"ANegativeTargetLikeFusewire", "InnerRun.*",
                    "-*ByTheServer", "InnerRun.Kept", "InnerRun.ByTheServer"},
        BothFilters{"AQuestionMarkAndAStar", "InnerRun.P?ss*", "InnerRun.*",
                    "InnerRun.Passes", "InnerRun.Also"},
        BothFilters{"ASlashInAParameterizedName", "*/InnerSlashTest.*",
                    "Cases/*", "Cases/InnerSlashTest.Named/HasSlash",
                    "InnerRun.Passes"},
        BothFilters{"BothSidesPositiveAndNegative",
                    "InnerRun.*-InnerRun.Dropped", "InnerRun.*-InnerRun.Also",
                    "InnerRun.Kept", "InnerRun.Dropped"}),
    bedrock::CaseName());

TEST(OwnFilterRun, NoCommonCaseFailsAndNamesBothFilters) {
  Child run = RunSelf({"--gtest_filter=InnerRun.Also"},
                      {{"GTEST_FILTER", "InnerRun.Passes"}});
  EXPECT_FALSE(run.ok) << run.output;
  EXPECT_THAT(run.output, HasSubstr("InnerRun.Passes"));
  EXPECT_THAT(run.output, HasSubstr("InnerRun.Also"));
  EXPECT_FALSE(Ran(run, "InnerRun.Passes")) << run.output;
  EXPECT_FALSE(Ran(run, "InnerRun.Also")) << run.output;
}

TEST(OwnFilterRun, AnEmptyShardPassesWhenTheWholeIntersectionDoesNot) {
  Child shard0 =
      RunSelf({"--gtest_filter=InnerRun.Passes"},
              {{"GTEST_FILTER", "InnerRun.Passes"},
               {"GTEST_TOTAL_SHARDS", "2"},
               {"GTEST_SHARD_INDEX", "0"}});
  Child shard1 =
      RunSelf({"--gtest_filter=InnerRun.Passes"},
              {{"GTEST_FILTER", "InnerRun.Passes"},
               {"GTEST_TOTAL_SHARDS", "2"},
               {"GTEST_SHARD_INDEX", "1"}});
  EXPECT_TRUE(shard0.ok || shard1.ok) << shard0.output << shard1.output;
  EXPECT_TRUE(shard0.ok) << shard0.output;
  EXPECT_TRUE(shard1.ok) << shard1.output;
  EXPECT_TRUE(Ran(shard0, "InnerRun.Passes") || Ran(shard1, "InnerRun.Passes"))
      << shard0.output << shard1.output;
}

TEST(OwnFilterRun, ListTestsShowsTheIntersection) {
  Child run = RunSelf({"--gtest_filter=InnerRun.*", "--gtest_list_tests"},
                      {{"GTEST_FILTER", "InnerRun.Passes"}});
  EXPECT_TRUE(run.ok) << run.output;
  EXPECT_THAT(run.output, HasSubstr("Passes"));
  EXPECT_THAT(run.output, Not(HasSubstr("Also")));
}

TEST(OwnFilterRun, RepeatRunsTheIntersectionEachTime) {
  Child run = RunSelf({"--gtest_filter=InnerRun.*", "--gtest_repeat=2"},
                      {{"GTEST_FILTER", "InnerRun.Passes"}});
  EXPECT_TRUE(run.ok) << run.output;
  EXPECT_TRUE(Ran(run, "InnerRun.Passes")) << run.output;
  EXPECT_FALSE(Ran(run, "InnerRun.Also")) << run.output;
  size_t first = run.output.find("[ RUN      ] InnerRun.Passes");
  EXPECT_NE(first, std::string::npos) << run.output;
  EXPECT_NE(run.output.find("[ RUN      ] InnerRun.Passes", first + 1),
            std::string::npos)
      << run.output;
}

TEST(OwnFilterRun, DisabledCasesStayDisabledUnlessAsked) {
  Child run = RunSelf({"--gtest_filter=InnerRun.*"},
                      {{"GTEST_FILTER", "InnerRun.*"}});
  EXPECT_TRUE(run.ok) << run.output;
  EXPECT_FALSE(Ran(run, "InnerRun.DISABLED_Off")) << run.output;
}

TEST(OwnFilterRun, DisabledCasesRunWhenAsked) {
  Child run =
      RunSelf({"--gtest_filter=InnerRun.DISABLED_Off",
               "--gtest_also_run_disabled_tests"},
              {{"GTEST_FILTER", "InnerRun.*"}});
  EXPECT_TRUE(run.ok) << run.output;
  EXPECT_TRUE(Ran(run, "InnerRun.DISABLED_Off")) << run.output;
}

}  // namespace
}  // namespace dcfs
