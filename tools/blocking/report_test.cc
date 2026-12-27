// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/blocking/report.h"

#include <string_view>

#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace dcfs {
namespace {

using ::testing::AllOf;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;

constexpr std::string_view kReport =
    "coroutines: 2\n"
    "\n"
    "A -> read\n"
    "    a.cc:1: read\n"
    "\n"
    "B -> sleep\n"
    "    b.cc:1: sleep\n"
    "\n"
    "not followed, a call through a pointer: 1\n"
    "    c.cc:1\n";

TEST(ReportProblemsTest, TheExpectedCallsAreNone) {
  EXPECT_THAT(ReportProblems(kReport, {"A -> read", "B -> sleep"}), IsEmpty());
  EXPECT_THAT(ReportProblems("coroutines: 1\n", {}), IsEmpty());
}

TEST(ReportProblemsTest, AnotherCallIsShownWithItsPath) {
  EXPECT_THAT(ReportProblems(kReport, {"A -> read"}),
              AllOf(HasSubstr("B -> sleep\n    b.cc:1: sleep\n"),
                    Not(HasSubstr("a.cc")), Not(HasSubstr("c.cc"))));
}

TEST(ReportProblemsTest, ACallThatWasNotFoundIsNamed) {
  EXPECT_THAT(
      ReportProblems(kReport, {"A -> read", "B -> sleep", "C -> fsync"}),
      HasSubstr("not found: C -> fsync"));
}

TEST(ReportProblemsTest, AReportOfNoCoroutineSaysNothing) {
  EXPECT_THAT(ReportProblems("coroutines: 0\n", {}),
              HasSubstr("no coroutine in it"));
  EXPECT_THAT(ReportProblems("", {}), HasSubstr("no coroutine in it"));
}

}  // namespace
}  // namespace dcfs
