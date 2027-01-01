// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tests and not proofs: no proof was tried. The output is read by a regular
// expression, and RE2 is another program's code.
#include "tools/redundant_tests/case_outcomes.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

// Each case with whether it failed.
std::vector<std::string> ResultsOf(std::string_view log) {
  CaseResults results;
  AddCaseResults(log, results);
  std::vector<std::string> texts;
  texts.reserve(results.size());
  for (const auto &[test, result] : results) {
    texts.push_back(absl::StrCat(test, result.failed ? " failed" : " passed"));
  }
  return texts;
}

TEST(AddCaseResultsTest, ReadsHowEachCaseEnded) {
  EXPECT_THAT(ResultsOf("\x1b[0;32m[ RUN      ] \x1b[mA.Passes\n"
                        "\x1b[0;32m[       OK ] \x1b[mA.Passes (0 ms)\n"
                        "\x1b[0;32m[ RUN      ] \x1b[mA.Fails\n"
                        "\x1b[0;31m[  FAILED  ] \x1b[mA.Fails (3 ms)\n"
                        "[ RUN      ] P/B.One/x\n"
                        "[  FAILED  ] P/B.One/x, where GetParam() = 1 (0 ms)\n"
                        "[ RUN      ] P/B.One/y\n"
                        "[       OK ] P/B.One/y (0 ms)\n"
                        "[ RUN      ] C/0.Typed\n"
                        "[       OK ] C/0.Typed (0 ms)\n"
                        "[ RUN      ] D.Skipped\n"
                        "[  SKIPPED ] D.Skipped (0 ms)\n"
                        "[  FAILED  ] 2 tests, listed below:\n"
                        "[  FAILED  ] A.Fails\n"),
              ElementsAre("A.Fails failed", "A.Passes passed", "B.One failed",
                          "C.Typed passed"));
}

TEST(AddCaseResultsTest, ACaseThatEndsTheProgramHasFailed) {
  EXPECT_THAT(ResultsOf("[ RUN      ] A.Passes\n"
                        "[       OK ] A.Passes (0 ms)\n"
                        "[ RUN      ] A.Crashes\n"
                        "Segmentation fault\n"),
              ElementsAre("A.Crashes failed", "A.Passes passed"));
}

TEST(MayRepeatTest, IsEachCaseThatMissesNothingOfIt) {
  CaseRecords records;
  AddResults(1,
             {{"A", {.failed = true}},
              {"B", {.failed = true}},
              {"C", {.failed = false}}},
             records);
  AddResults(2,
             {{"A", {.failed = false}},
              {"B", {.failed = true}},
              {"C", {.failed = false}}},
             records);
  EXPECT_THAT(MayRepeat(records, "A"), ElementsAre("B"));
  EXPECT_THAT(MayRepeat(records, "B"), IsEmpty());
  // What catches nothing, or did not run, may repeat any.
  EXPECT_THAT(MayRepeat(records, "C"), ElementsAre("A", "B"));
  EXPECT_THAT(MayRepeat(records, "D"), ElementsAre("A", "B", "C"));
}

TEST(MayRepeatTest, ACaseThatDidNotRunOnAMistakeDidNotMissIt) {
  CaseRecords records;
  AddResults(1, {{"A", {.failed = true}}}, records);
  AddResults(2, {{"A", {.failed = false}}, {"B", {.failed = false}}}, records);
  EXPECT_THAT(MayRepeat(records, "A"), ElementsAre("B"));
}

}  // namespace
}  // namespace bedrock
