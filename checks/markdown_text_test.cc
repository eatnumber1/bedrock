// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/markdown_text.h"

#include <optional>
#include <string_view>

#include "absl/strings/str_cat.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::ElementsAre;
using ::testing::FieldsAre;
using ::testing::IsEmpty;

TEST(MarkdownLines, SaysWhichAreInAFence) {
  EXPECT_THAT(MarkdownLines("a\n```\nb\n```\nc\n"),
              ElementsAre(FieldsAre("a", false), FieldsAre("```", true),
                          FieldsAre("b", true), FieldsAre("```", true),
                          FieldsAre("c", false)));
}

TEST(MarkdownLines, KnowsAFenceOfTildes) {
  EXPECT_THAT(MarkdownLines("~~~\nb\n~~~\nc\n"),
              ElementsAre(FieldsAre("~~~", true), FieldsAre("b", true),
                          FieldsAre("~~~", true), FieldsAre("c", false)));
}

TEST(CodeSpans, PairsRunsOfOneLength) {
  EXPECT_THAT(CodeSpans("a `b` ``c`d`` e"),
              ElementsAre(FieldsAre(2, 5), FieldsAre(6, 13)));
}

TEST(CodeSpans, PassesOverARunThatNothingCloses) {
  EXPECT_THAT(CodeSpans("``a `b`"), ElementsAre(FieldsAre(4, 7)));
}

TEST(SplitCodeSpanLines, FindsASpanOverALineBreak) {
  EXPECT_THAT(SplitCodeSpanLines("a\n\nb\nrun `bazel\ntest` now `c\nd`\n"),
              ElementsAre(4, 5));
}

class WholeCodeSpans
    : public testing::TestWithParam<bedrock::NamedInput<std::string_view>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(WholeCodeSpans, HaveNoSplitLine) {
  EXPECT_THAT(SplitCodeSpanLines(GetParam().input), IsEmpty());
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(Cases, WholeCodeSpans,
                         testing::Values(
                             bedrock::NamedInput<std::string_view>{
                                 "PassesOverWholeSpansAndFences",
                                 "a `b` c\n`d`\n\n```sh\n`x\ny`\n```\n"},
                             bedrock::NamedInput<std::string_view>{
                                 "EndsASpanWithItsParagraph",
                                 "a `b\n\nc` d\n| `e\n| f`\n"}),
                         bedrock::CaseName());

TEST(MarkdownFormProblemLines, FindsABulletThatIsNotADash) {
  EXPECT_THAT(MarkdownFormProblemLines("- a\n* b\n+ c\n"), ElementsAre(2, 3));
  EXPECT_THAT(MarkdownFormProblemLines("- a\n  * nested\n"), ElementsAre(2));
  EXPECT_THAT(MarkdownFormProblemLines("> * quoted\n"), ElementsAre(1));
  EXPECT_THAT(MarkdownFormProblemLines("*\tafter a tab\n"), ElementsAre(1));
  EXPECT_THAT(MarkdownFormProblemLines("- a\n*\n"), ElementsAre(2));
  // `+` makes no horizontal rule.
  EXPECT_THAT(MarkdownFormProblemLines("+ + +\n"), ElementsAre(1));
}

TEST(MarkdownFormProblemLines, PassesOverWhatIsNoBullet) {
  EXPECT_THAT(MarkdownFormProblemLines(
                  "- a\n\n*emphasis* opens a line\n\n**bold** too\n\n"
                  "* * *\n\n***\n\n> * * *\n\n1. one\n2. two\n"),
              IsEmpty());
}

TEST(MarkdownFormProblemLines, FindsAFenceWithNoLanguage) {
  EXPECT_THAT(MarkdownFormProblemLines("```\ncode\n```\n"), ElementsAre(1));
  EXPECT_THAT(MarkdownFormProblemLines("~~~\ncode\n~~~\n"), ElementsAre(1));
  EXPECT_THAT(MarkdownFormProblemLines("```sh\nx\n```\n\n```text\ny\n```\n"),
              IsEmpty());
  EXPECT_THAT(MarkdownFormProblemLines("  ```c++\ny\n  ```\n"), IsEmpty());
}

TEST(MarkdownFormProblemLines, PassesOverWhatAFenceHolds) {
  EXPECT_THAT(MarkdownFormProblemLines("```text\n* x\n+ y\n```\n"), IsEmpty());
  // A shorter fence does not close a longer one.
  EXPECT_THAT(MarkdownFormProblemLines("````text\n```\n* x\n```\n````\n- a\n"),
              IsEmpty());
}

TEST(MarkdownFormProblemLines, ClosesAFenceWithARunAloneOfItsLength) {
  EXPECT_THAT(MarkdownFormProblemLines("````text\n```\n* a\n````\n* b\n"),
              ElementsAre(5));
  EXPECT_THAT(MarkdownFormProblemLines("```text\n``` c\n* a\n```\n* b\n"),
              ElementsAre(5));
}

TEST(MarkdownFormProblemLines, TakesASpanOfThreeBackticksForNoFence) {
  EXPECT_THAT(MarkdownFormProblemLines("```a``` b\n* c\n"), ElementsAre(2));
}

TEST(FirstPersonLines, FindsEachLineThatHasOne) {
  EXPECT_THAT(FirstPersonLines("We do.\nIt is ours, and our own.\n"
                               "- I am\n\n| us |\n"),
              ElementsAre(1, 2, 3, 5));
}

TEST(FirstPersonLines, PassesOverQuotesCodeAndOtherWords) {
  EXPECT_THAT(
      FirstPersonLines("Russ: \"we\nmust\" stop.\n`our\nus` is code\n"
                       "I/O, us-ascii, use, weed\n\n```text\nwe\n```\n"),
      IsEmpty());
}

TEST(MarkdownHeadings, PassesOverFences) {
  EXPECT_THAT(MarkdownHeadings("# A  b\n\n```sh\n# c\n```\n### D ##\n"
                               "## C#\n#e\n####### f\n"),
              ElementsAre("A  b", "D", "C#"));
}

TEST(MarkdownAnchors, AreWhatGitHubMakesOfHeadings) {
  EXPECT_THAT(MarkdownAnchors("# Guest timeout (step 1)\n## C#\n## A-b_c\n"),
              ElementsAre("a-b_c", "c", "guest-timeout-step-1"));
  // The third takes the number after the one that the second has.
  EXPECT_THAT(MarkdownAnchors("# Dup\n# Dup 1\n# Dup\n# Dup\n"),
              ElementsAre("dup", "dup-1", "dup-2", "dup-3"));
}

TEST(MarkdownAnchors, HaveTheOnesThatThePageSets) {
  EXPECT_THAT(MarkdownAnchors("<a id=\"x\"></a> <a id=\"y\"></a>\n"
                              "```html\n<a id=\"z\"></a>\n```\n"),
              ElementsAre("x", "y"));
}

TEST(MarkdownLinks, SaysTheLineOfEachTarget) {
  EXPECT_THAT(MarkdownLinks("[a](b.md) [c\nd](/e#f)\n[g] (h)\n"),
              ElementsAre(FieldsAre("b.md", 1), FieldsAre("/e#f", 2)));
}

TEST(LinkedPath, OfASharedRuleIsItsPathInGroundrules) {
  constexpr std::string_view kBlob =
      "https://github.com/eatnumber1/bedrock/blob/";
  for (std::string_view commit : {"main", "1933e4a"}) {
    EXPECT_EQ(LinkedPath("a/b.md", absl::StrCat(kBlob, commit,
                                                "/docs/rules/style/a.md#x")),
              "docs/rules/style/a.md");
  }
  EXPECT_EQ(LinkedPath("a.md", absl::StrCat(kBlob, "main/README.md")),
            std::nullopt);
}

TEST(LinkedPath, StartsAtTheFileOrAtTheRoot) {
  EXPECT_EQ(LinkedPath("docs/a.md", "b.md"), "docs/b.md");
  EXPECT_EQ(LinkedPath("docs/rules/a.md", ".././c/b.md#x"), "docs/c/b.md");
  EXPECT_EQ(LinkedPath("docs/a.md", "/tools/x.cc#L1"), "tools/x.cc");
  EXPECT_EQ(LinkedPath("a.md", "docs/"), "docs");
  EXPECT_EQ(LinkedPath("a.md", "../b.md"), "../b.md");
  EXPECT_EQ(LinkedPath("a.md", "../../b.md"), "../../b.md");
}

TEST(LinkedPath, IsNoneForAUrlAndAnAnchor) {
  EXPECT_EQ(LinkedPath("a.md", "https://example.com/x"), std::nullopt);
  EXPECT_EQ(LinkedPath("a.md", "mailto:x"), std::nullopt);
  EXPECT_EQ(LinkedPath("a.md", "#here"), std::nullopt);
}

}  // namespace
}  // namespace groundrules
