// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/exceptions.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "groundrules/refusal.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using ::testing::StartsWith;

absl::StatusOr<std::vector<Exception>> Parse(std::string_view text) {
  return ParseExceptions(text, {"confession_comments", "another_check",
                                "absl_prefixed_status_macros", "binary_files",
                                "environment_variables"});
}

// A list with these rows.
std::string List(std::string_view rows) {
  return absl::StrCat("# Why it is here.\n# shrink-only: bar-count\n", rows,
                      "\n");
}

TEST(Exceptions, AListMayHaveNoRows) {
  EXPECT_THAT(Parse(""), IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(Parse("# Nothing yet.\n"), IsOkAndHolds(IsEmpty()));
}

TEST(Exceptions, AWrongRowIsAnErrorThatNamesItsLine) {
  struct Case {
    std::string_view rows;
    std::string_view problem;
  };
  for (const Case &wrong : std::vector<Case>{
           {.rows = "a.cc | why | confession_comments",
            .problem =
                "line 3 is not `PATH | REASON | CHECK | COUNT`: a.cc | why"},
           {.rows = "a.cc | w | h | confession_comments | 1",
            .problem = "line 3 is not `PATH"},
           {.rows = " | why | confession_comments | 1",
            .problem = "line 3 names no file"},
           {.rows = "a.cc | | confession_comments | 1",
            .problem = "line 3 has no reason"},
           {.rows = "a.cc | why | confessions | 1",
            .problem = "line 3 names no check"},
           {.rows = "a.cc | why | confession_comments | 0",
            .problem = "line 3 has no count"},
           {.rows = "a.cc | why | confession_comments | x",
            .problem = "line 3 has no count"},
           {.rows = "* | why | confession_comments | 2",
            .problem = "for which the count is 1"},
           {.rows = "a.cc | why | absl_prefixed_status_macros | 1",
            .problem = "line 3 names a check that has no exceptions"},
           {.rows = "* | why | absl_prefixed_status_macros | 1",
            .problem = "line 3 names a check that has no exceptions"},
           {.rows = "a.bin | russ likes it | binary_files | 1",
            .problem = "line 3 lets a binary file in without `russ, "},
           {.rows = "a.cc | russ likes it | environment_variables | 1",
            .problem = "line 3 needs a reason `third party: CODE`"},
           {.rows = "* | third party: | environment_variables | 1",
            .problem = "line 3 needs a reason `third party: CODE`"},
           {.rows = "a.cc | why | confession_comments | 1\n"
                    "a.cc | why not | confession_comments | 2",
            .problem = "line 4 is there twice"}}) {
    EXPECT_THAT(
        Parse(List(wrong.rows)),
        StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr(wrong.problem)))
        << wrong.rows;
  }
}

// No proof, and none tried: what is read is found by regular expressions, and
// crux-llvm has no stand-in for RE2.
TEST(Exceptions, ABinaryFileNeedsTheDayOfItsApproval) {
  EXPECT_THAT(
      Parse(List("a.bin | \"Yes\" (russ, 2026-12-28) | binary_files | 1")),
      IsOkAndHolds(SizeIs(1)));
}

// No proof, and none tried: what is read is found by regular expressions, and
// crux-llvm has no stand-in for RE2.
TEST(Exceptions, AnEnvironmentVariableNeedsWhoseItIs) {
  EXPECT_THAT(
      Parse(List("a.cc | third party: Bazel | environment_variables | 1\n"
                 "b.cc | to be removed: TABLE | environment_variables | 1")),
      IsOkAndHolds(SizeIs(2)));
}

// grows_tool reads the marker, and without it lets any row in.
TEST(Exceptions, AListWithRowsHasTheMarker) {
  EXPECT_THAT(Parse("a.cc | why | confession_comments | 1\n"),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("no line `# shrink-only: bar-count`")));
}

TEST(Exceptions, TheMarkerIsReadAsGrowsToolReadsIt) {
  constexpr std::string_view kRow = "\na.cc | why | confession_comments | 1\n";
  EXPECT_THAT(
      Parse(absl::StrCat("# shrink-only: bar-count approval=russ", kRow)),
      IsOkAndHolds(SizeIs(1)));
  for (std::string_view marker :
       {"# shrink-only: lines", "# shrink-only: bar-count prefix=b",
        "# shrink-only: no", "# shrink-only: bar-counts"}) {
    EXPECT_THAT(Parse(absl::StrCat(marker, kRow)),
                StatusIs(absl::StatusCode::kInvalidArgument))
        << marker;
  }
}

// `count` refusals of a check, "1" and so on.
std::vector<Refusal> Refusals(int count) {
  std::vector<Refusal> refusals;
  for (int i = 1; i <= count; ++i) {
    refusals.emplace_back(Phrase::About(absl::StrCat(i), "is wrong"),
                          Phrase("mend it"),
                          Rule("docs/rules/process/test-weakening.md"));
  }
  return refusals;
}

// What is left of `count` refusals of another_check for a.cc.
std::vector<std::string> Left(int count, std::string_view rows) {
  absl::StatusOr<std::vector<Exception>> exceptions = Parse(List(rows));
  if (!exceptions.ok()) return {exceptions.status().ToString()};
  return TextsOfRealRules(
      AfterExceptions("another_check", "a.cc", Refusals(count), *exceptions));
}

struct ExceptionRows {
  std::string_view name;
  std::string_view covers_both;
  std::string_view covers_none;
};

class ExceptionRowTest : public testing::TestWithParam<ExceptionRows> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(ExceptionRowTest, TakesOnlyTheRefusalsItCovers) {
  EXPECT_THAT(Left(2, GetParam().covers_both), IsEmpty());
  EXPECT_THAT(Left(1, GetParam().covers_none), ElementsAre(StartsWith("1: ")));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, ExceptionRowTest,
    testing::Values(ExceptionRows{"ACheckIsOffForEveryFile",
                                  "* | why | another_check | 1",
                                  "* | why | confession_comments | 1"},
                    ExceptionRows{"AFileMayBreakACheckAsOftenAsItsRowSays",
                                  "a.cc | why | another_check | 2",
                                  "b.cc | why | another_check | 1"}),
    bedrock::CaseName());

TEST(AfterExceptions, OneMoreIsRefusedWithEachThatWasFound) {
  EXPECT_THAT(
      Left(2, "a.cc | why | another_check | 1"),
      ElementsAre(StartsWith("1: "), StartsWith("2: "),
                  StartsWith("a.cc: breaks another_check 2 time(s), and the "
                             "list of exceptions says 1; fix: ")));
}

TEST(AfterExceptions, ACountThatIsTooHighIsRefused) {
  EXPECT_THAT(Left(1, "a.cc | why | another_check | 2"),
              ElementsAre(StartsWith("a.cc: breaks another_check 1 ")));
  EXPECT_THAT(Left(0, "a.cc | why | another_check | 1"),
              ElementsAre(StartsWith("a.cc: breaks another_check 0 ")));
}

}  // namespace
}  // namespace groundrules
