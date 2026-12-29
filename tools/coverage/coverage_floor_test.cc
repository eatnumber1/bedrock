// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/coverage/coverage_floor.h"

#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WEXITSTATUS here

#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "bedrock/environment.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::FieldsAre;
using ::testing::HasSubstr;
using ::testing::Not;

// 2 of 3 lines and 1 of 2 branches of lib/, and files that do not count.
constexpr std::string_view kReport =
    "SF:lib/a.cc\n"
    "DA:1,5\n"
    "DA:2,0\n"
    "BRDA:1,0,0,4\n"
    "BRDA:2,0,1,-\n"
    "LH:1\n"
    "LF:2\n"
    "end_of_record\n"
    "SF:lib/a.h\n"
    "DA:9,1\n"
    "end_of_record\n"
    "SF:lib/a_test.cc\n"
    "DA:1,0\n"
    "end_of_record\n"
    "SF:lib/testonly/b.cc\n"
    "DA:1,0\n"
    "end_of_record\n"
    "SF:library/c.cc\n"
    "DA:1,0\n"
    "end_of_record\n";

constexpr std::string_view kSources =
    "lib/a.cc\nlib/a.h\nlib/a_test.cc\nlib/testonly/c.cc\nlibrary/d.cc\n";

TEST(JudgeCoverageTest, PassesAtTheFloor) {
  ASSERT_OK_AND_ASSIGN(
      CoverageJudgement judgement,
      JudgeCoverage(kReport, "# Why.\n\nlib/ lines 66.66 branches 50.00  # x\n",
                    "", kSources));
  EXPECT_TRUE(judgement.passed);
  EXPECT_EQ(judgement.report,
            "lib/ lines 66.66 branches 50.00 (2 of 3 lines, 1 of 2 branches; "
            "the floor is lines 66.66 branches 50.00)\n");
}

TEST(JudgeCoverageTest, FailsBelowTheFloorOfLinesOrOfBranches) {
  for (std::string_view floor :
       {"lib/ lines 66.67 branches 0", "lib/ lines 0 branches 50.01"}) {
    ASSERT_OK_AND_ASSIGN(CoverageJudgement judgement,
                         JudgeCoverage(kReport, floor, "", kSources));
    EXPECT_FALSE(judgement.passed);
    EXPECT_THAT(judgement.report, HasSubstr("FAIL: lib/ is below its floor"));
  }
}

TEST(JudgeCoverageTest, FailsWhenTheFloorWasLowered) {
  for (std::string_view old :
       {"lib/ lines 60.01 branches 40", "lib/ lines 60 branches 40.01"}) {
    ASSERT_OK_AND_ASSIGN(
        CoverageJudgement judgement,
        JudgeCoverage(kReport, "lib/ lines 60 branches 40", old, kSources));
    EXPECT_FALSE(judgement.passed);
    EXPECT_THAT(judgement.report, HasSubstr("only ever raised"));
  }
}

TEST(JudgeCoverageTest, FailsWhenADirectoryLeftTheFloor) {
  ASSERT_OK_AND_ASSIGN(
      CoverageJudgement judgement,
      JudgeCoverage(kReport, "lib/ lines 60 branches 40",
                    "lib/ lines 60 branches 40\nother/ lines 1 branches 1",
                    kSources));
  EXPECT_FALSE(judgement.passed);
  EXPECT_THAT(judgement.report, HasSubstr("the floor of other/ is gone"));
}

TEST(JudgeCoverageTest, PassesWhenTheFloorRose) {
  ASSERT_OK_AND_ASSIGN(CoverageJudgement judgement,
                       JudgeCoverage(kReport, "lib/ lines 60 branches 40",
                                     "lib/ lines 59 branches 40", kSources));
  EXPECT_TRUE(judgement.passed) << judgement.report;
}

TEST(JudgeCoverageTest, FailsWhereTheReportHasNoLine) {
  ASSERT_OK_AND_ASSIGN(
      CoverageJudgement judgement,
      JudgeCoverage(kReport, "none/ lines 0 branches 0", "", ""));
  EXPECT_FALSE(judgement.passed);
  EXPECT_THAT(judgement.report, HasSubstr("the report has no line of none/"));
}

// A file that no test links has no line, so the percentages don't show it.
TEST(JudgeCoverageTest, FailsForASourceWithoutALine) {
  constexpr std::string_view kWithEmpty =
      "SF:lib/a.cc\nDA:1,1\nend_of_record\n"
      "SF:lib/unlinked.cc\nLH:0\nLF:0\nend_of_record\n";
  constexpr std::string_view kFiles =
      "lib/a.cc\nlib/unlinked.cc\nlib/plans/b.cc\n";
  ASSERT_OK_AND_ASSIGN(
      CoverageJudgement judgement,
      JudgeCoverage(kWithEmpty, "lib/ lines 0 branches 0", "", kFiles));
  EXPECT_FALSE(judgement.passed);
  EXPECT_THAT(judgement.report,
              AllOf(HasSubstr("no test measures lib/unlinked.cc"),
                    HasSubstr("no test measures lib/plans/b.cc")));

  constexpr std::string_view kNamed =
      "lib/ lines 0 branches 0\n"
      "unmeasured lib/unlinked.cc\nunmeasured lib/plans/\n";
  ASSERT_OK_AND_ASSIGN(judgement,
                       JudgeCoverage(kWithEmpty, kNamed, kNamed, kFiles));
  EXPECT_TRUE(judgement.passed) << judgement.report;
}

// No proof, and none tried: the floor is a text of any length, which is split
// into strings of any length.
TEST(NamesInFloorTest, AreThoseOfTheFloor) {
  EXPECT_THAT(NamesInFloor("lib/ lines 1 branches 1\n"
                           "unmeasured lib/plans/  # why\n"
                           "racy lib/hot.cc\n"
                           "unmeasured lib/a.cc\n"),
              IsOkAndHolds(FieldsAre(ElementsAre("lib/a.cc", "lib/plans/"),
                                     ElementsAre("lib/hot.cc"))));
  EXPECT_THAT(NamesInFloor("lib/a.cc"),
              StatusIs(absl::StatusCode::kInvalidArgument));
}

TEST(JudgeCoverageTest, FailsForAnUnmeasuredNameThatNoFileNeeds) {
  ASSERT_OK_AND_ASSIGN(
      CoverageJudgement judgement,
      JudgeCoverage(kReport,
                    "lib/ lines 0 branches 0\nunmeasured lib/a.cc\n"
                    "unmeasured lib/gone.cc",
                    "", kSources));
  EXPECT_FALSE(judgement.passed);
  EXPECT_THAT(judgement.report,
              AllOf(HasSubstr("lib/a.cc is measured or gone"),
                    HasSubstr("lib/gone.cc is measured or gone")));
}

TEST(JudgeCoverageTest, FailsForANewNameAmongTheUnmeasured) {
  ASSERT_OK_AND_ASSIGN(
      CoverageJudgement judgement,
      JudgeCoverage(kReport, "lib/ lines 0 branches 0\nunmeasured lib/new.cc",
                    "lib/ lines 0 branches 0", "lib/a.cc\nlib/new.cc\n"));
  EXPECT_FALSE(judgement.passed);
  EXPECT_THAT(judgement.report,
              HasSubstr("lib/new.cc is new among the unmeasured"));
}

// No proof: the rule is one comparison within the parser of a text, and
// crux-llvm would have to follow all of that. None was tried.
TEST(JudgeCoverageTest, TakesANewDirectoryThatOnlyTheProofsRun) {
  for (std::string_view name :
       {"lib/proof_only/", "lib/proof_only/new.cc", "lib/not_proof_only/"}) {
    ASSERT_OK_AND_ASSIGN(
        CoverageJudgement judgement,
        JudgeCoverage(
            kReport, absl::StrCat("lib/ lines 0 branches 0\nunmeasured ", name),
            "lib/ lines 0 branches 0",
            "lib/a.cc\nlib/proof_only/new.cc\nlib/not_proof_only/new.cc\n"));
    EXPECT_EQ(absl::StrContains(judgement.report, "new among the unmeasured"),
              name != "lib/proof_only/")
        << judgement.report;
  }
}

TEST(JudgeCoverageTest, FailsForACountThatWentBelowZero) {
  ASSERT_OK_AND_ASSIGN(
      CoverageJudgement judgement,
      JudgeCoverage("SF:lib/a.cc\nDA:7,1\nBRDA:7,0,0,4294967295\n"
                    "BRDA:9,0,0,4294967295\nend_of_record\n",
                    "lib/ lines 0 branches 0", "", ""));
  EXPECT_FALSE(judgement.passed);
  EXPECT_THAT(
      judgement.report,
      AllOf(HasSubstr("lib/a.cc:7 has a branch that ran 4294967295 times"),
            HasSubstr("lib/a.cc:9 has a branch that ran")));
}

// A model of refold's runs one branch five billion times.
// No proof, and none tried: the report is a text of any length, which is split
// into strings of any length.
TEST(JudgeCoverageTest, TakesALargeCountThatItsLineHasToo) {
  ASSERT_OK_AND_ASSIGN(
      CoverageJudgement judgement,
      JudgeCoverage("SF:lib/a.cc\nBRDA:7,0,0,4294967295\nDA:7,5000000000\n"
                    "end_of_record\n",
                    "lib/ lines 0 branches 0", "", "lib/a.cc\n"));
  EXPECT_TRUE(judgement.passed) << judgement.report;
}

// Two tests ran the branches of lib/a.cc 5, 0 and -7 times, and one of them
// each time counted below zero.
// No proof, and none tried: the report is a text of any length, which is split
// into strings of any length.
TEST(JudgeCoverageTest, ReadsACountBelowZeroOfARacyFile) {
  constexpr std::string_view kRacy =
      "SF:lib/a.cc\nDA:7,9\n"
      "BRDA:7,0,0,8589934597\n"
      "BRDA:7,0,1,4294967296\n"
      "BRDA:7,0,2,4294967289\n"
      "end_of_record\n";
  CoverageJudgement judgement;
  for (std::string_view name : {"lib/a.cc", "lib/"}) {
    ASSERT_OK_AND_ASSIGN(
        judgement,
        JudgeCoverage(kRacy,
                      absl::StrCat("lib/ lines 0 branches 33.33\nracy ", name),
                      "", "lib/a.cc\n"));
    EXPECT_TRUE(judgement.passed) << judgement.report;
    EXPECT_THAT(judgement.report, HasSubstr("1 of 3 branches"));
  }

  ASSERT_OK_AND_ASSIGN(
      judgement, JudgeCoverage(kRacy, "lib/ lines 0 branches 0\nracy lib/b.cc",
                               "", "lib/a.cc\n"));
  EXPECT_FALSE(judgement.passed);
  EXPECT_THAT(judgement.report,
              AllOf(HasSubstr("lib/a.cc:7 has a branch that ran"),
                    HasSubstr("lib/b.cc is racy and not in the report")));
}

TEST(JudgeCoverageTest, RefusesAFloorThatItCannotRead) {
  for (std::string_view floor :
       {"", "# nothing\n", "lib/ lines 5", "lib lines 5 branches 5",
        "lib/ branches 5 lines 5", "lib/ lines 5 lines 5",
        "lib/ lines x branches 5", "lib/ lines 5 branches 101",
        "lib/ lines -1 branches 5", "lib/ lines nan branches 5",
        "lib/ lines 5 branches 5\nlib/ lines 5 branches 5",
        "lib/ lines 5 branches 5\nracy"}) {
    EXPECT_THAT(JudgeCoverage(kReport, floor, "", kSources),
                StatusIs(absl::StatusCode::kInvalidArgument))
        << floor;
  }
  EXPECT_THAT(JudgeCoverage(kReport, "lib/ lines 5 branches 5", "lib/", ""),
              StatusIs(absl::StatusCode::kInvalidArgument));
}

TEST(JudgeCoverageTest, RefusesAReportThatItCannotRead) {
  for (std::string_view report :
       {"SF:lib/a.cc\nDA:1,1\n", "DA:1,1\n", "SF:lib/a.cc\nDA:1\n",
        "SF:lib/a.cc\nDA:1,x\n", "SF:lib/a.cc\nDA:1,-1\n",
        "SF:lib/a.cc\nBRDA:1,0,0\n", "SF:lib/a.cc\nBRDA:1,0,0,x\n"}) {
    EXPECT_THAT(JudgeCoverage(report, "lib/ lines 0 branches 0", "", ""),
                StatusIs(absl::StatusCode::kInvalidArgument))
        << report;
  }
}

absl::StatusOr<ProgramRun> RunTool(const std::vector<std::string> &arguments) {
  absl::flat_hash_map<std::string, std::string> environment;
  ASSIGN_OR_RETURN(environment, ReadEnvironment());
  std::string program = environment["COVERAGE_FLOOR"];
  std::vector<std::string> argv = {program};
  argv.insert(argv.end(), arguments.begin(), arguments.end());
  return RunProgram(program, argv, Capture::kOutput);
}

std::string WrittenTo(std::string_view name, std::string_view text) {
  std::string path = absl::StrCat(testing::TempDir(), "/", name);
  EXPECT_THAT(WriteStringToFile(path, text), IsOk());
  return path;
}

TEST(CoverageFloorTest, SaysInItsExitCodeWhetherTheReportPasses) {
  std::string report = WrittenTo("report", kReport);
  std::string floor = WrittenTo("floor", "lib/ lines 60 branches 40\n");
  std::string high = WrittenTo("high", "lib/ lines 90 branches 40\n");
  std::string none = WrittenTo("none", "");
  std::string sources = WrittenTo("sources", kSources);
  ASSERT_OK_AND_ASSIGN(ProgramRun passes,
                       RunTool({report, floor, none, sources}));
  EXPECT_EQ(WEXITSTATUS(passes.wait_status), 0);
  EXPECT_THAT(passes.output,
              AllOf(HasSubstr("lib/ lines 66.66"), Not(HasSubstr("FAIL"))));
  ASSERT_OK_AND_ASSIGN(ProgramRun fails,
                       RunTool({report, floor, high, sources}));
  EXPECT_EQ(WEXITSTATUS(fails.wait_status), 1);
  ASSERT_OK_AND_ASSIGN(ProgramRun missing,
                       RunTool({report, floor, "/none", sources}));
  EXPECT_EQ(WEXITSTATUS(missing.wait_status), 2);
  ASSERT_OK_AND_ASSIGN(ProgramRun usage, RunTool({report, floor, none}));
  EXPECT_EQ(WEXITSTATUS(usage.wait_status), 2);
}

}  // namespace
}  // namespace bedrock
