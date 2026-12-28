// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// No proof of the whole: the texts are read with absl's splitting and hash
// tables, for which crux-llvm has no stand-ins. None was tried: one of
// StrSplit and one of flat_hash_map would come first, each with a proof of its
// own. Which line only closes is proved (only_closes/).
#include "tools/coverage/reached_by_proofs.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/environment.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/process.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::HasSubstr;

constexpr std::string_view kSource =
    "int f(int a) {\n"
    "  if (a) {\n"
    "    g(\n"
    "    );  // both\n"
    "  }\n"
    "  h();\n"
    "}\n";

absl::StatusOr<std::string> Source(std::string_view path) {
  if (path == "lib/a.cc") return std::string(kSource);
  return NotFoundErrorBuilder() << path;
}

// AddReachedLines, of which most tests want the report alone.
absl::StatusOr<std::string> LcovWith(std::string_view lcov,
                                     std::string_view reached) {
  ASSIGN_OR_RETURN(CoverageWithProofs made,
                   AddReachedLines(lcov, reached, Source));
  return made.lcov;
}

// The report of lib/a.cc with these records of lines.
std::string Report(std::string_view records) {
  return absl::StrCat("SF:lib/a.cc\n", records, "end_of_record\n");
}

TEST(AddReachedLinesTest, ALineThatNoTestRanCountsAsRunOnce) {
  EXPECT_THAT(
      LcovWith(Report("DA:1,5\nDA:2,5\nDA:3,0\nDA:6,0\nLH:2\nLF:4\n"),
               "reached lib/a.cc:2\n"
               "reached lib/a.cc:3\n"
               "missed lib/a.cc:6\n"),
      IsOkAndHolds(Report("DA:1,5\nDA:2,5\nDA:3,1\nDA:6,0\nLH:3\nLF:4\n")));
}

TEST(AddReachedLinesTest, WhatClosesABlockGoesWithTheLineAboveIt) {
  EXPECT_THAT(LcovWith(Report("DA:3,0\nDA:4,0\nDA:5,0\nDA:6,0\nDA:7,0\n"),
                       "reached lib/a.cc:3\n"),
              IsOkAndHolds(Report("DA:3,1\nDA:4,1\nDA:5,1\nDA:6,0\nDA:7,0\n")));
}

TEST(AddReachedLinesTest, TheBranchesOfSuchALineAreLeftOut) {
  EXPECT_THAT(LcovWith(Report("BRDA:2,0,0,-\nBRDA:2,0,1,-\n"
                              "BRDA:6,0,0,4\nBRDA:6,0,1,0\nBRF:4\nBRH:1\n"
                              "DA:2,0\nDA:6,4\n"),
                       "reached lib/a.cc:2\n"),
              IsOkAndHolds(Report("BRDA:6,0,0,4\nBRDA:6,0,1,0\nBRF:2\nBRH:1\n"
                                  "DA:2,1\nDA:6,4\n")));
}

TEST(AddReachedLinesTest, SaysHowMuchItChanged) {
  ASSERT_OK_AND_ASSIGN(
      CoverageWithProofs made,
      AddReachedLines(Report("BRDA:3,0,0,-\nBRDA:3,0,1,-\nBRDA:6,0,0,4\n"
                             "DA:3,0\nDA:4,0\nDA:5,0\nDA:6,4\n"),
                      "reached lib/a.cc:3\n", Source));
  EXPECT_EQ(made.lines_added, 3);
  EXPECT_EQ(made.branches_left_out, 2);
}

// A check of the report could not see that it was cut off.
TEST(AddReachedLinesTest, AReportThatEndsWithinARecordIsAnError) {
  EXPECT_THAT(LcovWith(Report("DA:3,0\n") + "SF:lib/b.cc\nDA:1,0\n", ""),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("within the record of lib/b.cc")));
}

// What is no line of the source is no line that a proof runs either, and a
// record that has no number is left as it is.
TEST(AddReachedLinesTest, OtherRecordsOfAFileStayAsTheyAre) {
  constexpr std::string_view kOthers =
      "BRDA:7,0,0,-\nBRDA:7,0,1,2\nDA:x,0\nDA:1,0\nDA:999,0\n";
  EXPECT_THAT(LcovWith(Report(absl::StrCat(kOthers, "DA:3,0\n")),
                       "reached lib/a.cc:3\n"),
              IsOkAndHolds(Report(absl::StrCat(kOthers, "DA:3,1\n"))));
  EXPECT_THAT(LcovWith(Report("BRDA:7,0,0,-\nBRF:1\nBRH:0\nDA:3,0\n"),
                       "reached lib/a.cc:3\n"),
              IsOkAndHolds(Report("BRDA:7,0,0,-\nBRF:1\nBRH:0\nDA:3,1\n")));
}

// Nor is the source of a file read that no proof names.
TEST(AddReachedLinesTest, OtherFilesStayAsTheyAre) {
  constexpr std::string_view kOther =
      "SF:lib/b.cc\nDA:3,0\nLF:9\nend_of_record\n";
  EXPECT_THAT(LcovWith(kOther, "reached lib/a.cc:3\n"), IsOkAndHolds(kOther));
}

TEST(AddReachedLinesTest, WhatItCannotReadIsAnError) {
  for (std::string_view reached :
       {"lib/a.cc:3\n", "reached lib/a.cc\n", "reached lib/a.cc:x\n"}) {
    EXPECT_THAT(
        LcovWith(Report("DA:3,0\n"), reached),
        StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("FILE:LINE")))
        << reached;
  }
  EXPECT_THAT(
      LcovWith("SF:lib/b.cc\nDA:3,0\nend_of_record\n", "reached lib/b.cc:3\n"),
      StatusIs(absl::StatusCode::kNotFound));
}

std::string WrittenTo(std::string_view name, std::string_view text) {
  std::string path = absl::StrCat(testing::TempDir(), "/", name);
  EXPECT_THAT(WriteStringToFile(path, text), IsOk());
  return path;
}

TEST(ReachedByProofsTest, TakesTheReportsOfAllProofs) {
  ASSERT_OK_AND_ASSIGN(auto environment, ReadEnvironment());
  std::string program = environment["REACHED_BY_PROOFS"];
  std::string made = absl::StrCat(testing::TempDir(), "/made");
  WrittenTo("a.cc", kSource);
  std::vector<std::string> argv = {
      program,
      WrittenTo("one", "reached a.cc:3\n"),
      WrittenTo("other", "reached a.cc:6\n"),
      WrittenTo("lcov", "SF:a.cc\nDA:3,0\nDA:6,0\nend_of_record\n"),
      testing::TempDir(),
      made};
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunProgram(program, argv, Capture::kOutput));
  EXPECT_EQ(run.wait_status, 0) << run.output;
  EXPECT_EQ(run.output,
            "2 lines that only proofs run, 0 of their branches left out\n");
  EXPECT_THAT(ReadFileToString(made),
              IsOkAndHolds("SF:a.cc\nDA:3,1\nDA:6,1\nend_of_record\n"));
}

TEST(ReachedByProofsTest, SaysWhatItCannotRead) {
  ASSERT_OK_AND_ASSIGN(auto environment, ReadEnvironment());
  std::string program = environment["REACHED_BY_PROOFS"];
  std::string reached = WrittenTo("reached", "reached none.cc:3\n");
  std::string lcov =
      WrittenTo("none.lcov", "SF:none.cc\nDA:3,0\nend_of_record\n");
  struct Case {
    std::vector<std::string> args;
    std::string_view says;
  };
  std::vector<Case> cases = {
      {.args = {lcov, "."}, .says = "usage: "},
      {.args = {reached, "no-lcov", ".", "made"}, .says = "no-lcov"},
      {.args = {"no-report", lcov, ".", "made"}, .says = "no-report"},
      {.args = {reached, lcov, "no-sources", "made"},
       .says = "no-sources/none.cc"},
  };
  for (Case &wrong : cases) {
    wrong.args.insert(wrong.args.begin(), program);
    ASSERT_OK_AND_ASSIGN(ProgramRun run,
                         RunProgram(program, wrong.args, Capture::kOutput));
    EXPECT_EQ(DescribeWaitStatus(run.wait_status), "exited with status 2");
    EXPECT_THAT(run.output, HasSubstr(wrong.says));
  }
}

}  // namespace
}  // namespace bedrock
