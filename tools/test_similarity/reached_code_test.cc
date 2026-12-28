// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/test_similarity/reached_code.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Pair;
using ::testing::UnorderedElementsAre;

std::vector<std::string> Prefixes() { return {"lib/", "other/"}; }

TEST(ParseReachedCodeTest, HasTheLinesAndTheSidesOfBranchesThatRan) {
  EXPECT_THAT(ParseReachedCode("SF:lib/a.cc\n"
                               "FNDA:1,f\n"
                               "DA:1,5\n"
                               "DA:2,0\n"
                               "BRDA:1,0,0,4\n"
                               "BRDA:1,0,1,0\n"
                               "BRDA:2,0,0,-\n"
                               "end_of_record\n"
                               "SF:other/b.h\n"
                               "DA:7,1,checksum\n",
                               Prefixes()),
              IsOkAndHolds(UnorderedElementsAre("lib/a.cc:1", "lib/a.cc:1:0:0",
                                                "other/b.h:7")));
}

TEST(ParseReachedCodeTest, HasHowOftenEachRan) {
  EXPECT_THAT(
      ParseReachedCode("SF:/proc/self/cwd/lib/a.cc\nDA:1,5\nBRDA:1,0,0,4\n",
                       Prefixes(), Points::kTimes),
      IsOkAndHolds(UnorderedElementsAre("lib/a.cc:1 5", "lib/a.cc:1:0:0 4")));
}

TEST(ParseReachedCodeTest, LeavesOutTestsAndOtherDirectories) {
  EXPECT_THAT(ParseReachedCode("SF:lib/a_test.cc\nDA:1,1\n"
                               "SF:lib/testonly/b.cc\nDA:1,1\n"
                               "SF:library/c.cc\nDA:1,1\n",
                               Prefixes()),
              IsOkAndHolds(IsEmpty()));
}

TEST(ParseReachedCodeTest, ARecordWithoutACountIsAnError) {
  for (std::string_view record : {"DA:1", "DA:1,x", "BRDA:1,0,0"}) {
    std::string lcov("SF:lib/a.cc\n");
    lcov.append(record);
    EXPECT_THAT(ParseReachedCode(lcov, Prefixes()),
                StatusIs(absl::StatusCode::kInvalidArgument,
                         HasSubstr(std::string(record))));
  }
}

TEST(ReadTestLogsTest, NamesTheTestsAndJoinsTheirShards) {
  std::string logs = absl::StrCat(::testing::TempDir(), "/logs");
  for (std::string_view directory :
       {"", "/lib", "/lib/x", "/lib/x/a_test", "/lib/x/a_test/shard_1_of_2",
        "/lib/x/a_test/shard_2_of_2", "/lib/x/b_test", "/lib/x/c_test",
        "/top_test"}) {
    ASSERT_THAT(MakeDirectory(absl::StrCat(logs, directory)), IsOk());
  }
  for (const auto &[file, lcov] :
       std::vector<std::pair<std::string, std::string>>{
           {"/lib/x/a_test/shard_1_of_2/coverage.dat",
            "SF:lib/a.cc\nDA:1,1\nDA:2,1\n"},
           {"/lib/x/a_test/shard_2_of_2/coverage.dat",
            "SF:lib/a.cc\nDA:1,1\nDA:3,1\n"},
           {"/lib/x/b_test/coverage.dat", "SF:lib/a.cc\nDA:1,1\n"},
           {"/lib/x/c_test/test.log", "SF:lib/a.cc\nDA:1,1\nDA:2,1\n"},
           {"/top_test/coverage.dat", "SF:lib/a.cc\nDA:4,1\nDA:5,1\n"}}) {
    ASSERT_THAT(WriteStringToFile(absl::StrCat(logs, file), lcov), IsOk());
  }
  EXPECT_THAT(
      ReadTestLogs(logs, Prefixes(), /*least=*/2),
      IsOkAndHolds(ElementsAre(
          Pair("//:top_test", UnorderedElementsAre("lib/a.cc:4", "lib/a.cc:5")),
          Pair("//lib/x:a_test",
               UnorderedElementsAre("lib/a.cc:1", "lib/a.cc:2",
                                    "lib/a.cc:3")))));
}

// The ranking in words: `TEST in IN SHARE`.
std::vector<std::string> Ranked(const ReachedByTest &reached, double least) {
  std::vector<std::string> ranked;
  for (const Containment &pair : RankContainments(reached, least)) {
    ranked.push_back(
        absl::StrFormat("%s in %s %.3f", pair.test, pair.in, pair.share));
  }
  return ranked;
}

TEST(RankContainmentsTest, WhatFewTestsRunCountsForMore) {
  // `start` weighs log(4/4) = 0, `x` and `y` log(4/2) and `z` log(4/1), twice
  // as much. So small is in big but for z: 2 of 4.
  EXPECT_THAT(Ranked({{"small", {"start", "x", "z", "y"}},
                      {"big", {"start", "x", "y", "p", "q", "r"}},
                      {"none", {"start"}},
                      {"also_none", {"start"}}},
                     /*least=*/0.1),
              ElementsAre("small in big 0.500"));
}

TEST(RankContainmentsTest, TheHighestShareIsFirstAndLowOnesAreLeftOut) {
  ReachedByTest reached = {{"a", {"1", "2"}},
                           {"b", {"1", "2", "3", "4", "5"}},
                           {"c", {"1", "6", "7", "8"}},
                           {"d", {"9"}}};
  // `1` weighs log(4/3), `2` log(4/2) and the others log(4/1).
  EXPECT_THAT(Ranked(reached, /*least=*/0.05),
              ElementsAre("a in b 1.000", "a in c 0.293", "c in b 0.065"));
  EXPECT_THAT(Ranked(reached, /*least=*/0.95), ElementsAre("a in b 1.000"));
}

TEST(RankContainmentsTest, TwoTestsOfTheSameCodeAreOnePair) {
  EXPECT_THAT(Ranked({{"b", {"1"}}, {"a", {"1"}}, {"c", {"2"}}}, 0.95),
              ElementsAre("a in b 1.000"));
}

}  // namespace
}  // namespace bedrock
