// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// testonly/example_test runs the whole check on real code. This is what it
// can't show: the numbers, the ways, and what is not read.
//
// No proof tried: crux-llvm has no stand-in for Abseil's hash tables, of which
// the search is made.
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/blocking/blocking_calls.h"
#include "tools/bounded/bounded_work.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::EndsWith;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::Pair;

constexpr double kMostSteps = 1000;

std::string ReportOf(std::string_view lines, std::string_view list = "",
                     double most_steps = kMostSteps) {
  KnownCalls known;
  EXPECT_THAT(known.Add(list), IsOk());
  absl::StatusOr<WorkOfProgram> program = ReadWork(lines);
  EXPECT_THAT(program, IsOk());
  if (!program.ok()) return "";
  return ReportText(FindUnboundedWork(*program, known, most_steps));
}

TEST(BoundedWorkTest, CountsTheMostThatAnyWayRuns) {
  ASSERT_OK_AND_ASSIGN(WorkOfProgram program,
                       ReadWork("function\ta.resume\t10\n"
                                "call\t3\ta.cc:1\tfew\tmany\n"
                                "call\t1\ta.cc:2\tknown\n"
                                "function\ta.destroy\t50\n"
                                "function\tfew\t5\n"
                                "function\tmany\t20\n"
                                "function\tknown\t900\n"));
  KnownCalls known;
  ASSERT_THAT(known.Add("accept|known|for a test"), IsOk());
  // 10, three times 20, and one for what is known.
  constexpr double kSteps = 71;
  BoundedReport report = FindUnboundedWork(program, known, kSteps);
  EXPECT_THAT(report.steps, ElementsAre(Pair("a", kSteps)));
  EXPECT_THAT(report.unbounded, IsEmpty());
  EXPECT_THAT(ReportText(FindUnboundedWork(program, known, kSteps - 1)),
              HasSubstr("a -> too many steps\n    71, and 70 are the most\n"));
}

TEST(BoundedWorkTest, ACauseIsNamedOnceWithTheShortestWay) {
  constexpr std::string_view kProgram =
      "function\ta.resume\t1\n"
      "call\t1\ta.cc:1\tlonger\n"
      "call\t1\ta.cc:2\tloops\n"
      "function\tb.resume\t1\n"
      "call\t1\tb.cc:1\tloops\n"
      "function\tlonger\t1\n"
      "call\t1\tl.cc:1\tloops\n"
      "function\tloops\t1\n"
      "problem\tloop\tl.cc:2\n"
      "problem\tloop\tl.cc:3\n";
  EXPECT_THAT(ReportOf(kProgram), HasSubstr("\na -> loop in loops\n"
                                            "    a.cc:2: loops\n"
                                            "    l.cc:2\n"
                                            "    (and 1 more coroutines)\n"));
  EXPECT_THAT(ReportOf(kProgram, "never|loops"), Not(HasSubstr(" -> ")));
  // Only those two kinds say that much.
  EXPECT_THAT(ReportOf(kProgram, "waits|loops"), HasSubstr(" -> "));
}

TEST(BoundedWorkTest, ReadsWhatACoroutineDoesBeforeItsFirstWait) {
  EXPECT_THAT(ReportOf("function\ta\t1\n"
                       "problem\tloop\ta.cc:1\n"
                       "function\ta.resume\t1\n"),
              HasSubstr("a -> loop in a\n"));
}

TEST(BoundedWorkTest, EndsWhereFunctionsCallEachOther) {
  EXPECT_THAT(ReportOf("function\ta.resume\t1\n"
                       "call\t1\ta.cc:1\tone\n"
                       "function\tone\t1\n"
                       "call\t1\ta.cc:2\tother\n"
                       "function\tother\t1\n"
                       "call\t1\ta.cc:3\tone\n"),
              HasSubstr("a -> recursion in one\n    a.cc:1: one\n"));
}

// A coroutine is destroyed with those that it has made, at most once each. The
// b of the other file is another one, whatever its number is.
TEST(BoundedWorkTest, CountsTheEndOfWhatACoroutineMakes) {
  EXPECT_THAT(ReportOf("function\ta.resume\t10\n"
                       "call\t2\ta.cc:1\thelper\n"
                       "function\ta.destroy\t5\n"
                       "function\thelper\t0\n"
                       "call\t1\th.cc:1\tb.1\n"
                       "function\tb.1\t3\nfile\tb.cc\n"
                       "makes\t1\tb.destroy.5\n"
                       "function\tb.resume.4\t1\nfile\tb.cc\n"
                       "makes\t3\tc.destroy\n"
                       "function\tb.destroy.5\t100\nfile\tb.cc\n"
                       "function\tb.resume.5\t1\nfile\tother.cc\n"
                       "function\tc.resume\t1\n"
                       "function\tc.destroy\t20\n"),
              // Two times b.1, with 3 to make it, 100 to end it and 60 to end
              // each c.
              HasSubstr("    336 a\n"));
}

// A destruction whose coroutine is not there is a function as any other.
TEST(BoundedWorkTest, WhatHasNoBodyIsFound) {
  EXPECT_THAT(ReportOf("function\ta.resume\t1\n"
                       "call\t1\ta.cc:1\tdecode2\n"
                       "function\tb.destroy\t1\n"),
              HasSubstr("a -> decode2 (not in a list of known calls)\n"
                        "    a.cc:1: decode2\n"));
}

TEST(BoundedWorkTest, WhatNoCoroutineReachesIsNoFinding) {
  EXPECT_THAT(ReportOf("function\ta.resume\t2\n"
                       "function\tmain\t1\n"
                       "problem\tloop\tm.cc:1\n"),
              EndsWith("two waits:\n    2 a\n"));
}

TEST(ReadWorkTest, RefusesALineItDoesNotKnow) {
  for (std::string_view line :
       {"function\ta", "function\ta\tmany", "problem\tloop\ta.cc:1",
        "call\t1\ta.cc:1\tb", "function\ta\t1\ncall\t1\ta.cc:1",
        "function\ta\t1\ncall\tmany\ta.cc:1\tb", "makes\t1\tb",
        "function\ta\t1\nmakes\tb", "function\ta\t1\nmakes\tmany\tb",
        "file\ta.cc", "warning", "function\ta\t1\ncalls\t1\ta.cc:1\tb"}) {
    EXPECT_THAT(ReadWork(line), StatusIs(absl::StatusCode::kInvalidArgument))
        << line;
  }
}

}  // namespace
}  // namespace dcfs
