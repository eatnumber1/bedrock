// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/confession_comments.h"

#include <string_view>

#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::StartsWith;

TEST(ConfessionComments, RefusesEachPhrase) {
  for (std::string_view phrase :
       {"cannot happen", "can't happen", "shouldn't happen", "just in case",
        "be exact anyway", "defensive", "paranoia", "for safety",
        "Cannot Happen"}) {
    EXPECT_THAT(TextsOfRealRules(ConfessionComments(
                    "a/b.cc", absl::StrCat("int a;\n// It is ", phrase,
                                           ", so return.\nint b;\n"))),
                ElementsAre(AllOf(StartsWith("a/b.cc:2: "),
                                  HasSubstr(absl::StrCat("(", phrase, ")")))))
        << phrase;
  }
}

TEST(ConfessionComments, RefusesAPhraseOverTwoLinesOnce) {
  EXPECT_THAT(TextsOfRealRules(ConfessionComments("a.h", R"src(
// The count is below zero, which cannot
// happen.
/* Checked again, just
 * in case. */
int a;  // be exact
        // anyway
)src")),
              ElementsAre(StartsWith("a.h:2: "), StartsWith("a.h:4: "),
                          StartsWith("a.h:6: ")));
}

TEST(ConfessionComments, NamesTheLineThatHasTheWholePhrase) {
  EXPECT_THAT(TextsOfRealRules(ConfessionComments(
                  "a.cc", "// The branch is\n// defensive.\n")),
              ElementsAre(StartsWith("a.cc:2: ")));
}

TEST(ConfessionComments, AsksForADesignWithoutTheBranch) {
  EXPECT_THAT(
      TextsOfRealRules(ConfessionComments("a.cc", "// This cannot happen.\n")),
      ElementsAre(
          AllOf(HasSubstr("; fix: change the design so that"),
                HasSubstr("do not just delete or reword the comment"))));
}

TEST(ConfessionComments, PassesOverCodeOtherWordsAndCommentsApart) {
  EXPECT_THAT(TextsOfRealRules(ConfessionComments("a.cc", R"src(
const char *k = "cannot happen";
int defensive = 1;
// An interruption must not happen here. Defensively is another word.
// The kernel cannot
int b;
// happen to ask.
)src")),
              IsEmpty());
}

}  // namespace
}  // namespace groundrules
