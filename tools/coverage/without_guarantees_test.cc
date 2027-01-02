// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// No proof, and none tried: it reads texts of any length with re2 and hash
// tables, for which there are no stand-ins. What the lint holds to be a
// guarantee's alone is for //tools/tidy_plugin:definitions_test.
#include "tools/coverage/without_guarantees.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/process.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::HasSubstr;

// A list has no `guarantee lines` of a guarantee's function that something else
// uses too.
constexpr std::string_view kFunctions =
    "function F(int)\n  at a.h:1\n  symbol f\n"
    "function bedrock::Guarantee<&F>::Allows(int)\n"
    "  at a.h:11\n  guarantee lines 10-12\n  symbol allows\n"
    "function bedrock::Guarantee<&F>::Used(int)\n"
    "  at a.h:14\n  symbol used\n";

TEST(WithoutGuaranteesTest, OnlyWhatAGuaranteeAloneUsesIsLeftOut) {
  constexpr std::string_view kOther =
      "SF:b.h\nBRDA:11,0,0,-\nBRF:1\nDA:11,0\nLF:1\nend_of_record\n";
  EXPECT_THAT(
      WithoutGuarantees(
          absl::StrCat("SF:a.h\nBRDA:9,0,0,1\nBRDA:11,0,0,-\nBRF:2\nBRH:1\n"
                       "DA:9,1\nDA:10,0\nDA:11,0\nDA:12,0\nDA:13,0\nDA:14,0\n"
                       "LF:6\nLH:1\nend_of_record\n",
                       kOther),
          {{"function G()\n  at b.h:1\n", std::string(kFunctions)}}),
      IsOkAndHolds(absl::StrCat("SF:a.h\nBRDA:9,0,0,1\nDA:9,1\nDA:13,0\n"
                                "DA:14,0\nend_of_record\n",
                                kOther)));
}

TEST(WithoutGuaranteesTest, WhatItCannotReadIsAnError) {
  for (std::string_view functions :
       {"refused a.h:3: nothing proves it\n",
        "function F()\n  at a.h:1\n  guarantee lines 1\n",
        "function F()\n  guarantee lines 1-2\n"}) {
    EXPECT_THAT(WithoutGuarantees("SF:a.h\nend_of_record\n",
                                  {{std::string(functions)}}),
                StatusIs(absl::StatusCode::kInvalidArgument))
        << functions;
  }
}

std::string WrittenTo(std::string_view name, std::string_view text) {
  std::string path = absl::StrCat(testing::TempDir(), "/", name);
  EXPECT_THAT(WriteStringToFile(path, text), IsOk());
  return path;
}

TEST(WithoutGuaranteesMainTest, WritesTheReport) {
  std::string program = TestArgument("without_guarantees");
  std::string made = absl::StrCat(testing::TempDir(), "/made");
  std::vector<std::string> argv = {
      program, WrittenTo("functions", kFunctions),
      WrittenTo("lcov", "SF:a.h\nDA:11,0\nend_of_record\n"), made};
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunProgram(program, argv, Capture::kOutput));
  EXPECT_EQ(run.wait_status, 0) << run.output;
  EXPECT_THAT(ReadFileToString(made), IsOkAndHolds("SF:a.h\nend_of_record\n"));
}

TEST(WithoutGuaranteesMainTest, SaysWhatItCannotDo) {
  std::string program = TestArgument("without_guarantees");
  std::string lcov = WrittenTo("lcov", "SF:a.h\nend_of_record\n");
  std::string refused = WrittenTo("refused", "refused a.h:3: no proof\n");
  for (const std::vector<std::string> &wrong :
       {std::vector<std::string>{"usage: ", "lcov", "made"},
        {"without_guarantees: ", refused, "no-lcov", "made"},
        {"without_guarantees: ", "no-functions", lcov, "made"},
        {"without_guarantees: ", refused, lcov, "made"}}) {
    std::vector<std::string> argv = wrong;
    argv.front() = program;
    ASSERT_OK_AND_ASSIGN(ProgramRun run,
                         RunProgram(program, argv, Capture::kOutput));
    EXPECT_EQ(DescribeWaitStatus(run.wait_status), "exited with status 2");
    EXPECT_THAT(run.output, HasSubstr(wrong.front()));
  }
}

}  // namespace
}  // namespace bedrock
