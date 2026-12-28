// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/test_similarity/planted_mistakes.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/test_similarity/reached_code.h"
#include "weakens/command_runner.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Pair;
using ::testing::SizeIs;
using ::testing::UnorderedElementsAre;

TEST(ParseOutcomesTest, ReadsBazelsSummary) {
  EXPECT_THAT(
      ParseOutcomes("INFO: Build completed, 3 tests FAILED\n"
                    "//a:cached_test            (cached) PASSED in 3.0s\n"
                    "//a:sharded_test    PASSED in 3 out of 3 in 9s\n"
                    "  Stats over 3 runs: max = 9s\n"
                    "//a:flaky_test      FLAKY, failed in 1 out of 2 in 5s\n"
                    "//a:failed_test     FAILED in 2 out of 3 in 5s\n"
                    "  /tmp/a/test.log\n"
                    "//a:slow_test       TIMEOUT in 60.0s\n"
                    "@other//a:x_test    FAILED TO BUILD\n"
                    "//a:never_test      NO STATUS\n"
                    "//a:nothing\n"),
      UnorderedElementsAre(Pair("//a:cached_test", TestOutcome::kPassed),
                           Pair("//a:sharded_test", TestOutcome::kPassed),
                           Pair("//a:flaky_test", TestOutcome::kPassed),
                           Pair("//a:failed_test", TestOutcome::kFailed),
                           Pair("//a:slow_test", TestOutcome::kFailed),
                           Pair("@other//a:x_test", TestOutcome::kUnknown),
                           Pair("//a:never_test", TestOutcome::kUnknown)));
}

TEST(ParsePairsTest, TakesTheLastTwoWordsOfALine) {
  ASSERT_OK_AND_ASSIGN(std::vector<TestPair> pairs,
                       ParsePairs("# Why.\n0.99 //:a //:b\n\n//:c //:d\n"));
  ASSERT_THAT(pairs, SizeIs(2));
  EXPECT_EQ(pairs[0].test, "//:a");
  EXPECT_EQ(pairs[0].in, "//:b");
  EXPECT_EQ(pairs[1].test, "//:c");
  EXPECT_THAT(ParsePairs("//:a"), StatusIs(absl::StatusCode::kInvalidArgument));
}

TEST(ParseMistakesTest, ReadsWhatMutateGenerateWrites) {
  ASSERT_OK_AND_ASSIGN(
      std::vector<PlantedMistake> mistakes,
      ParseMistakes(R"([{"file": "lib/a.cc", "function": "F", "line": 7,
                         "operator": "x", "op": "delete-call", "start": 3,
                         "end": 5, "replacement": ";", "id": 1}])"));
  ASSERT_THAT(mistakes, SizeIs(1));
  EXPECT_EQ(mistakes[0].file, "lib/a.cc");
  EXPECT_EQ(mistakes[0].line, 7);
  EXPECT_EQ(mistakes[0].start, 3u);
  EXPECT_EQ(mistakes[0].end, 5u);
  EXPECT_EQ(mistakes[0].replacement, ";");
  EXPECT_EQ(mistakes[0].what, "lib/a.cc:7 (F) delete-call");
}

TEST(ParseMistakesTest, SaysWhatIsMissing) {
  EXPECT_THAT(ParseMistakes("{}"),
              StatusIs(absl::StatusCode::kInvalidArgument));
  EXPECT_THAT(ParseMistakes("[{}]"),
              StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("line")));
  EXPECT_THAT(ParseMistakes(R"([{"line": 1, "start": 1}])"),
              StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("end")));
  EXPECT_THAT(ParseMistakes(R"([{"line": 1, "start": 1, "end": 1}])"),
              StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("file")));
}

// The file in which the mistakes are planted.
constexpr std::string_view kCode = "0123456789\n";

// Stands in for git and Bazel: a test fails if the code has a character that
// the test is said to catch.
class FakeTools : public groundrules::CommandRunner {
 public:
  explicit FakeTools(std::string file) : file_(std::move(file)) {}

  absl::StatusOr<groundrules::CommandResult> Run(
      std::span<const std::string> argv) override {
    if (argv.front() == "git") {
      return groundrules::CommandResult{.output = dirt};
    }
    ASSIGN_OR_RETURN(std::string code, ReadFileToString(file_));
    ran.push_back(code);
    ran_afresh.push_back(absl::c_linear_search(argv, "--nocache_test_results"));
    groundrules::CommandResult result;
    for (const std::string &word : argv) {
      if (!absl::StartsWith(word, "//")) continue;
      std::string_view how = "PASSED in 1s";
      if (absl::StrContains(code, 'B')) {
        how = "FAILED TO BUILD";
      } else if (Fails(word, code)) {
        how = "FAILED in 1s";
      }
      absl::StrAppend(&result.output, word, " ", how, "\n");
    }
    return result;
  }

  std::string dirt;
  // Each run's code.
  std::vector<std::string> ran;
  // And whether it took no result from Bazel's cache.
  std::vector<bool> ran_afresh;

 private:
  // //:small catches a, s and x, and f once; //:big catches a, b and x.
  bool Fails(std::string_view test, std::string_view code) const {
    if (test == "//:small" && absl::StrContains(code, 'f')) {
      // Only the first time.
      return absl::c_count(ran, code) == 1;
    }
    return absl::c_any_of(
        test == "//:small" ? std::string_view("asx") : std::string_view("abx"),
        [&](char c) { return absl::StrContains(code, c); });
  }

  std::string file_;
};

class JudgePairsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_THAT(WriteStringToFile(file_, kCode), IsOk());
  }

  // Puts each of `letters` in place of the first digit, on line 1.
  absl::StatusOr<std::vector<PairVerdict>> Judge(std::string_view letters,
                                                 int limit = 100) {
    std::vector<PlantedMistake> mistakes;
    for (char letter : letters) {
      mistakes.push_back({.file = "a.cc",
                          .line = 1,
                          .start = 0,
                          .end = 1,
                          .replacement = std::string(1, letter),
                          .what = std::string(1, letter)});
    }
    return JudgeThese(mistakes, limit);
  }

  absl::StatusOr<std::vector<PairVerdict>> JudgeThese(
      const std::vector<PlantedMistake> &mistakes, int limit = 100) {
    return JudgePairs(
        tools_,
        {.tree = ::testing::TempDir(),
         .bazel_test = {"bazel", "test"},
         .limit = limit},
        {{.test = "//:small", .in = "//:big"}}, mistakes,
        {{"//:small", {"a.cc:1", "a.cc:2"}}, {"//:big", {"a.cc:1", "a.cc:3"}}},
        [&](std::string_view line) { progress_.emplace_back(line); });
  }

  void TearDown() override {
    EXPECT_THAT(ReadFileToString(file_), IsOkAndHolds(kCode));
  }

  std::string file_ = absl::StrCat(::testing::TempDir(), "/a.cc");
  FakeTools tools_{file_};
  std::vector<std::string> progress_;
};

TEST_F(JudgePairsTest, CountsWhoCaughtTheMistakes) {
  ASSERT_OK_AND_ASSIGN(std::vector<PairVerdict> verdicts, Judge("abbooo"));
  ASSERT_THAT(verdicts, SizeIs(1));
  EXPECT_THAT(verdicts[0].only_test, IsEmpty());
  EXPECT_EQ(verdicts[0].both, 1);
  EXPECT_EQ(verdicts[0].only_in, 2);
  EXPECT_EQ(verdicts[0].neither, 3);
  EXPECT_THAT(progress_, SizeIs(6));
  EXPECT_THAT(progress_, ::testing::Contains(HasSubstr("a: caught by 2 of 2")));
}

TEST_F(JudgePairsTest, AMistakeThatOnlyTheSmallerCatchesClosesThePair) {
  ASSERT_OK_AND_ASSIGN(std::vector<PairVerdict> verdicts, Judge("ssss"));
  EXPECT_EQ(verdicts[0].only_test, "s");
  // With no mistake, with the first one, and with it again.
  EXPECT_THAT(tools_.ran, ElementsAre(kCode, "s123456789\n", "s123456789\n"));
  // Else the pass of the bigger one would be the first run's.
  EXPECT_THAT(tools_.ran_afresh, ElementsAre(false, false, true));
}

TEST_F(JudgePairsTest, AFailureThatDoesNotComeAgainSaysNothing) {
  ASSERT_OK_AND_ASSIGN(std::vector<PairVerdict> verdicts, Judge("f"));
  EXPECT_THAT(tools_.ran, SizeIs(3));
  EXPECT_THAT(verdicts[0].only_test, IsEmpty());
  EXPECT_EQ(verdicts[0].both + verdicts[0].only_in + verdicts[0].neither, 0);
}

TEST_F(JudgePairsTest, AMistakeThatDoesNotBuildSaysNothing) {
  ASSERT_OK_AND_ASSIGN(std::vector<PairVerdict> verdicts, Judge("B"));
  EXPECT_THAT(verdicts[0].only_test, IsEmpty());
  EXPECT_EQ(verdicts[0].both + verdicts[0].only_in + verdicts[0].neither, 0);
}

TEST_F(JudgePairsTest, PlantsNoMoreThanTheLimit) {
  EXPECT_THAT(Judge("ooooo", /*limit=*/2), IsOk());
  EXPECT_THAT(tools_.ran, SizeIs(3));
}

TEST_F(JudgePairsTest, TheLimitCountsOnlyWhatIsPlanted) {
  // chosen: so many that one of them comes first, whatever the order.
  constexpr size_t kNotPlanted = 50;
  std::vector<PlantedMistake> mistakes(
      kNotPlanted, {.file = "a.cc", .line = 2, .what = "not planted"});
  mistakes.push_back({.file = "a.cc",
                      .line = 1,
                      .start = 0,
                      .end = 1,
                      .replacement = "o",
                      .what = "planted"});
  EXPECT_THAT(JudgeThese(mistakes, /*limit=*/1), IsOk());
  EXPECT_THAT(progress_, ElementsAre(HasSubstr("planted: caught by 0 of 2")));
}

TEST_F(JudgePairsTest, PlantsOnlyOnLinesThatBothRun) {
  EXPECT_THAT(JudgeThese({{.file = "a.cc", .line = 2},
                          {.file = "a.cc", .line = 3},
                          {.file = "b.cc", .line = 1}}),
              IsOk());
  EXPECT_THAT(tools_.ran, ElementsAre(kCode));
}

TEST_F(JudgePairsTest, AMistakePastTheEndOfTheFileIsAnError) {
  EXPECT_THAT(
      JudgeThese({{.file = "a.cc", .line = 1, .start = 5, .end = 500}}),
      StatusIs(absl::StatusCode::kOutOfRange, HasSubstr("another commit")));
}

TEST_F(JudgePairsTest, ATreeThatIsNotCleanIsLeftAlone) {
  tools_.dirt = " M a.cc\n";
  EXPECT_THAT(Judge("a"), StatusIs(absl::StatusCode::kFailedPrecondition,
                                   HasSubstr("a.cc")));
  EXPECT_THAT(tools_.ran, IsEmpty());
}

TEST_F(JudgePairsTest, ATestThatFailsWithNoMistakeIsAnError) {
  ASSERT_THAT(WriteStringToFile(file_, "b"), IsOk());
  EXPECT_THAT(Judge("a"),
              StatusIs(absl::StatusCode::kFailedPrecondition,
                       AllOf(HasSubstr("//:big"),
                             ::testing::Not(HasSubstr("//:small")))));
  ASSERT_THAT(WriteStringToFile(file_, kCode), IsOk());
}

TEST(JudgePairsOfUnknownTestsTest, APairWithoutCoverageIsAnError) {
  FakeTools tools("");
  for (const ReachedByTest &reached :
       {ReachedByTest{{"//:a", {}}}, ReachedByTest{{"//:b", {}}}}) {
    EXPECT_THAT(JudgePairs(tools, {}, {{.test = "//:a", .in = "//:b"}}, {},
                           reached, [](std::string_view) {}),
                StatusIs(absl::StatusCode::kNotFound));
  }
}

}  // namespace
}  // namespace bedrock
