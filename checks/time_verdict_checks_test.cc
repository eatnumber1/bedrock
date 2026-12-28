// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: what is read is found by regular expressions, and
// crux-llvm has no stand-in for RE2.
#include "checks/time_verdict_checks.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::EndsWith;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using ::testing::StartsWith;

std::vector<std::string> VerdictsOf(std::string_view text) {
  return TextsOfRealRules(TimeVerdictsExplained("a_test.cc", text));
}

// A test that reads the clock into `before` and then does `lines`.
std::string TestThatDoes(std::string_view lines) {
  return absl::StrCat("TEST(A, B) {\n  absl::Time before = absl::Now();\n",
                      lines, "}\n");
}

TEST(TimeVerdictsExplained, RefusesAComparisonByItsLine) {
  EXPECT_THAT(
      VerdictsOf(TestThatDoes("  Run();\n  EXPECT_LT(absl::Now() - before,\n"
                              "            absl::Seconds(5));\n")),
      ElementsAre(
          AllOf(StartsWith("a_test.cc:4: a test compares how long something "
                           "took; fix: "),
                EndsWith("; see docs/rules/style/load-agnostic-tests.md"))));
}

TEST(TimeVerdictsExplained, KnowsEachFormOfAComparison) {
  for (std::string_view lines : {
           "  EXPECT_GE(absl::Now() - before, kWait);\n",
           "  ASSERT_LE(absl::Now() - before, kWait) << 1;\n",
           "  EXPECT_NEAR(Ms(absl::Now() - before), 5, 1);\n",
           "  EXPECT_THAT(absl::Now() - before, Lt(kWait));\n",
           "  EXPECT_THAT(absl::Now() - before, AllOf(Ge(a), Le(b)));\n",
           "  EXPECT_TRUE(absl::Now() - before < kWait);\n",
           "  Check(absl::Now() - before > a, absl::Now() - before < b);\n",
           "  if (kWait <= absl::Now() - before) return;\n",
           "  bool slow = a && absl::Now() - before > kWait;\n",
           "  while (absl::Now() < before + kWait) Run();\n",
           "  EXPECT_LT(absl::Since(before), kWait);\n",
           "  auto took = absl::Now() - before;\n  EXPECT_LT(took, kWait);\n",
           "  Duration took(absl::Now() - before);\n  EXPECT_LT(took, 5);\n",
           "  auto took{absl::Now() - before};\n  EXPECT_LT(took, 5);\n",
           "  auto end = before + kWait;\n  if (absl::Now() > end) return;\n",
           "  took += Ms(absl::Now() - before);\n  EXPECT_LT(took, kWait);\n",
       }) {
    EXPECT_THAT(VerdictsOf(TestThatDoes(lines)), SizeIs(1)) << lines;
  }
}

TEST(TimeVerdictsExplained, KnowsEachClock) {
  for (std::string_view reading : {
           "auto t = absl::Now();\n",
           "int64_t t = absl::GetCurrentTimeNanos();\n",
           "auto t = std::chrono::steady_clock::now();\n",
           "time_t t = time(nullptr);\n",
           "double t = absl::base_internal::CycleClock::Now();\n",
           "timespec t;\nclock_gettime(CLOCK_MONOTONIC, &t);\n",
           "timeval t;\ngettimeofday(&t, nullptr);\n",
           "ASSERT_OK_AND_ASSIGN(timespec t, syscalls::clock_gettime(kId));\n",
           "ASSIGN_OR_RETURN(auto t, syscalls::clock_gettime(kId));\n",
       }) {
    EXPECT_THAT(VerdictsOf(absl::StrCat("void F() {\n", reading,
                                        "EXPECT_LT(At(t) - start, 5);\n}\n")),
                SizeIs(1))
        << reading;
  }
}

TEST(TimeVerdictsExplained, FollowsAReadingThroughTheFile) {
  constexpr std::string_view kClock =
      "int64_t Raw() {\n  return absl::GetCurrentTimeNanos();\n}\n"
      "int64_t Ms() { return Raw() / 1000; }\n";
  EXPECT_THAT(VerdictsOf(absl::StrCat(kClock,
                                      "TEST(A, B) {\n  int64_t start = Ms();\n"
                                      "  EXPECT_LT(Ms() - start, 5);\n}\n")),
              ElementsAre(StartsWith("a_test.cc:7: ")));
  EXPECT_THAT(
      VerdictsOf(absl::StrCat(
          kClock, "int64_t Between(int64_t a, int64_t b) { return b - a; }\n",
          "TEST(A, B) {\n  int64_t start = Ms();\n"
          "  EXPECT_LT(Between(start, Ms()), 5);\n"
          "  EXPECT_LT(Between(1, 2), 5);\n}\n")),
      ElementsAre(StartsWith("a_test.cc:8: ")));
  // The member that the first test compares is set below it.
  EXPECT_THAT(
      VerdictsOf("TEST_F(A, B) { EXPECT_GE(end_ - start_, 5); }\n"
                 "void A::SetUp() { start_ = absl::GetCurrentTimeNanos(); }\n"
                 "void A::TearDown() { start_ = 0; }\n"),
      ElementsAre(StartsWith("a_test.cc:1: ")));
}

TEST(TimeVerdictsExplained, PassesOverWhatIsNoSpeed) {
  for (std::string_view lines : {
           // Which came first.
           "  EXPECT_LE(before, absl::Now());\n",
           "  EXPECT_GE(file.ctime, before);\n",
           // An equality is exact, so nothing that was measured.
           "  EXPECT_EQ(Rows(before), 5);\n",
           "  EXPECT_THAT(Rows(before), SizeIs(5));\n",
           "  EXPECT_LT(count - 1, kMost);\n",
           "  EXPECT_LT(options.timeout, absl::Seconds(5));\n",
           "  n = absl::Now() - before;\n  n = Read();\n  EXPECT_LT(n, 5);\n",
           "  std::vector<int> times;\n  LOG(INFO) << absl::Now() - before;\n",
           "  clock_gettime(kId, &times[0]);\n  EXPECT_LT(times[1] - 1, 5);\n",
           "  // EXPECT_LT(absl::Now() - before, kWait);\n",
       }) {
    EXPECT_THAT(VerdictsOf(TestThatDoes(lines)), IsEmpty()) << lines;
  }
}

TEST(TimeVerdictsExplained, ForgetsTheNamesOfAnotherFunction) {
  EXPECT_THAT(VerdictsOf(absl::StrCat(
                  TestThatDoes("  Run();\n"),
                  "TEST(A, C) {\n  EXPECT_LT(after - before, 5);\n}\n")),
              IsEmpty());
}

// `if` is no function that reads a clock because one of its blocks does.
TEST(TimeVerdictsExplained, TakesABlockForNoFunction) {
  EXPECT_THAT(VerdictsOf("A::A() : a_{1} { if (a_) { return absl::Now(); } }\n"
                         "int F() { if (a) { return 1; } return 0; }\n"
                         "TEST(A, B) { EXPECT_LT(F() - 1, 5); }\n"),
              IsEmpty());
}

TEST(TimeVerdictsExplained, ReadsCodeWhoseBracketsDoNotMatch) {
  EXPECT_THAT(VerdictsOf("int F() { ) < 5; }\n"), IsEmpty());
  EXPECT_THAT(VerdictsOf("int F() { return absl::Now() - before < 5"),
              SizeIs(1));
}

TEST(TimeVerdictsExplained, TakesAReasonInOrDirectlyAboveTheStatement) {
  constexpr std::string_view kVerdict =
      "  EXPECT_GE(absl::Now() - before, kInterval);\n";
  EXPECT_THAT(
      VerdictsOf(TestThatDoes(absl::StrCat(
          "  // lower bound: the commit waits for the interval\n", kVerdict))),
      IsEmpty());
  EXPECT_THAT(
      VerdictsOf(TestThatDoes(
          "  EXPECT_GE(absl::Now() - before, 5);  // lower bound: it waits\n")),
      IsEmpty());
  EXPECT_THAT(VerdictsOf(TestThatDoes(
                  "  EXPECT_GE(absl::Now() - before, 5);  // It waits\n")),
              SizeIs(1));
  for (std::string_view comment :
       {"  // Waits for the interval.\n", "  // lower bound:\n",
        "  // lower bound: the commit waits\n\n",
        "  // hang guard: the limit of the harness\n"}) {
    EXPECT_THAT(VerdictsOf(TestThatDoes(absl::StrCat(comment, kVerdict))),
                SizeIs(1))
        << comment;
  }
}

}  // namespace
}  // namespace groundrules
