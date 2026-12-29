// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tests and not proofs: no proof was tried. The lines are read by regular
// expressions, and RE2 is another program's code.
#include "tools/own_mistakes/catches_lines.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

TEST(ParseCatchesLinesTest, ReadsEachLineAndWhatItGoesOnIn) {
  ASSERT_OK_AND_ASSIGN(
      std::vector<NamedMistake> mistakes,
      ParseCatchesLines(
          "Title\n\nText that Catches: nothing\n\n"
          "Catches: A.B in a/b.cc: `x(1,\n"
          "  y)` becomes `x(2, y)`; kind: kOneMore,\n"
          "  new here\n"
          "Catches: A.C in a/c.cc: `z();` becomes ``; kind: none: it is z\n"
          "Co-Authored-By: N\n"));
  ASSERT_EQ(mistakes.size(), 2U);
  EXPECT_EQ(mistakes[0].test, "A.B");
  EXPECT_EQ(mistakes[0].file, "a/b.cc");
  EXPECT_EQ(mistakes[0].before, "x(1, y)");
  EXPECT_EQ(mistakes[0].after, "x(2, y)");
  EXPECT_EQ(mistakes[1].test, "A.C");
  EXPECT_THAT(mistakes[1].after, IsEmpty());
}

TEST(ParseCatchesLinesTest, NamesALineOfAnotherForm) {
  EXPECT_THAT(ParseCatchesLines("Catches: A.B a typo\n"),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("'Catches: A.B a typo' is not")));
}

// Else nobody hears that the program should learn the kind.
TEST(ParseCatchesLinesTest, RefusesALineThatDoesNotSayTheKind) {
  for (std::string_view end : {"", "; kind:", "; kind: none", "; kind: none:",
                               "; kind: none, as it is", "; kind: WHAT"}) {
    EXPECT_THAT(ParseCatchesLines(absl::StrCat(
                    "Catches: A.B in a.cc: `x` becomes `y`", end, "\n")),
                StatusIs(absl::StatusCode::kInvalidArgument,
                         HasSubstr("switched_mistakes.h")))
        << end;
  }
}

TEST(WithNamedMistakeTest, ChangesTheOneText) {
  EXPECT_THAT(WithNamedMistake("a; x(1,\n  y); b;",
                               {.before = "x(1, y)", .after = "z"}),
              IsOkAndHolds("a; z; b;"));
}

TEST(WithNamedMistakeTest, RefusesATextThatIsThereTwiceOrNot) {
  for (std::string_view text : {"x + x", "y"}) {
    EXPECT_THAT(
        WithNamedMistake(text, {.file = "a.cc", .before = "x", .after = "z"}),
        StatusIs(absl::StatusCode::kInvalidArgument,
                 HasSubstr("a.cc does not have `x` once")))
        << text;
  }
}

}  // namespace
}  // namespace bedrock
