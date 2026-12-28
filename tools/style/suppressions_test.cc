// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/style/suppressions.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace dcfs {
namespace {

using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using ::testing::StartsWith;

// The problems of `text`, the source `path`, with a dash inside the words
// that begin and end a range: clang-tidy reads those in our strings too, as
// real.
std::vector<std::string> Problems(std::string_view path,
                                  std::string_view text) {
  return SuppressionProblems(
      path, absl::StrReplaceAll(text, {{"NOLINT-", "NOLINT"}}));
}

struct AcceptedSource {
  std::string_view name;
  std::string_view path;
  std::string_view text;
};

class AcceptedSuppressionTest : public testing::TestWithParam<AcceptedSource> {
};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(AcceptedSuppressionTest, HasNoProblem) {
  EXPECT_THAT(Problems(GetParam().path, GetParam().text), IsEmpty());
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, AcceptedSuppressionTest,
    testing::Values(
        AcceptedSource{
            "OneWithItsChecksAndAReasonHasNone", "dcfs/g.cc",
            "int a;  // NOLINT(misc-a): the linker resolves this name\n"
            "// The linker resolves this name, so it is external.\n"
            "// NOLINTNEXTLINE(misc-a,misc-b)\n"
            "int b;\n"
            "// A macro cannot take the braces the check wants.\n"
            "int c;  // NOLINT-BEGIN(bugprone-x.y)\n"
            "int d;  /* NOLINT(misc-a) the macro needs it here */\n"
            "// NOLINT-END\n"},
        AcceptedSource{"OneInALiteralIsNone", "dcfs/s.cc",
                       "const char *a = \"// NOLINT\";\n"
                       "const char *b = R\"(\n// NOLINT\n)\";\n"
                       "const char *d = \"a \\\" NOLINT\";\n"}),
    bedrock::CaseName());

TEST(SuppressionProblemsTest, TheReasonMayEndABlockCommentAbove) {
  EXPECT_THAT(Problems("dcfs/g.cc",
                       "/* The linker resolves this name. */\n"
                       "int a;  // NOLINT(misc-a)\n"
                       "/* This name is external:\n"
                       "   the linker resolves it there. */\n"
                       "int b;  // NOLINT(misc-a)\n"),
              IsEmpty());
  EXPECT_THAT(Problems("dcfs/g.cc", "// short\nint a;  // NOLINT(misc-a)\n"),
              SizeIs(1));
}

TEST(SuppressionProblemsTest, NamesEachOneWithoutThem) {
  EXPECT_THAT(
      Problems("dcfs/b.cc",
               "int a;  // NOLINT\n"
               "int b;  // NOLINT(misc-a)\n"
               "int c;  // NOLINT(*): because of reasons here\n"
               "int d;  // NOLINTNEXTLINE(misc-a): short\n"
               "int e;\n"
               "// NOLINT-BEGIN\n"
               "int f;\n"
               "// NOLINT(misc-a)\n"
               "int g;  // NOLINT(misc-a)\n"
               "int h;  // NOLINT(misc-a): a real reason here\n"),
      ElementsAre(StartsWith("dcfs/b.cc:1: "), StartsWith("dcfs/b.cc:2: "),
                  StartsWith("dcfs/b.cc:3: "), StartsWith("dcfs/b.cc:4: "),
                  StartsWith("dcfs/b.cc:6: "), StartsWith("dcfs/b.cc:8: "),
                  StartsWith("dcfs/b.cc:9: ")));
}

// clang-tidy honours it.
TEST(SuppressionProblemsTest, ACommentThatMentionsOneIsOne) {
  EXPECT_THAT(
      Problems("dcfs/m.cc",
               "int a;  // we avoid NOLINT here\n"
               "/* a block\n   NOLINT */\n"),
      ElementsAre(StartsWith("dcfs/m.cc:1: "), StartsWith("dcfs/m.cc:3: ")));
}

TEST(SuppressionProblemsTest, OneOfAMatcherIsRefused) {
  for (std::string_view comment :
       {"// NOLINT(custom-banned-std) the reason is here",
        "// NOLINT(misc-a, custom-banned-std) the reason is x",
        "// NOLINTNEXTLINE(custom-function) because reasons",
        "// NOLINT-BEGIN(custom-door-twin-call) because of reasons"}) {
    EXPECT_THAT(Problems("dcfs/x.cc", absl::StrCat("int a;  ", comment)),
                ElementsAre(HasSubstr("a matcher of tools/style_matchers")))
        << comment;
  }
  EXPECT_THAT(
      Problems("dcfs/x.cc", "int a;  // NOLINT(custom-*) because of reasons"),
      SizeIs(1));
}

// A macro has its approval from the list of them, not from who writes it.
TEST(SuppressionProblemsTest, OneOfTheMacroCheckIsRefused) {
  for (std::string_view comment :
       {"// NOLINT(bedrock-macro-definition) the reason is here",
        "// NOLINT(misc-a, bedrock-macro-definition) the reason is x",
        "// NOLINTNEXTLINE(bedrock-macro-definition): it is very handy",
        "// NOLINT-BEGIN(bedrock-macro-definition) because of reasons"}) {
    EXPECT_THAT(Problems("dcfs/x.cc", absl::StrCat(comment, "\n#define A 1")),
                ElementsAre(HasSubstr("tools/approved_macros.txt")))
        << comment;
  }
  EXPECT_THAT(
      Problems("dcfs/x.cc",
               "int a;  // NOLINT(bedrock-constant-comment) this has a reason"),
      IsEmpty());
}

constexpr std::string_view kDenies =
    "Checks: >\n  -*,\n  misc-*,\n  -misc-a\nWarningsAsErrors: '*'\n";

TEST(DenialProblemsTest, ADeniedCheckNeedsItsReason) {
  EXPECT_THAT(DenialProblems(
                  absl::StrCat("# Denied:\n#   misc-a: because.\n", kDenies)),
              IsEmpty());
  EXPECT_THAT(
      DenialProblems(kDenies),
      ElementsAre(
          ".clang-tidy denies misc-a with no `#   misc-a: reason` line"));
  EXPECT_THAT(
      DenialProblems("Checks: '-*,misc-*,-misc-a'\nWarningsAsErrors: '*'\n"),
      SizeIs(1));
}

TEST(DenialProblemsTest, AConfigurationWithNoChecksIsRefused) {
  EXPECT_THAT(DenialProblems("WarningsAsErrors: '*'\n"),
              ElementsAre(".clang-tidy has no Checks"));
}

TEST(DenialProblemsTest, AMatcherCannotBeDenied) {
  EXPECT_THAT(
      DenialProblems(
          "Checks: >\n  -*,\n  custom-*,\n  -custom-banned-std\nX: 1\n"),
      ElementsAre(
          AllOf(HasSubstr("custom-banned-std"), HasSubstr("a custom check"))));
}

TEST(DenialProblemsTest, TheMacroCheckCannotBeDenied) {
  EXPECT_THAT(DenialProblems("#   bedrock-macro-definition: because.\n"
                             "Checks: >\n  -*,\n  -bedrock-macro-definition\n"
                             "X: 1\n"),
              ElementsAre(AllOf(HasSubstr("bedrock-macro-definition"),
                                HasSubstr("tools/approved_macros.txt"))));
  EXPECT_THAT(DenialProblems("Checks: >\n  -*,\n  -bedrock-*\nX: 1\n"),
              ElementsAre(HasSubstr("tools/approved_macros.txt")));
}

TEST(HasReasonTest, CountsWordsAndNotPunctuation) {
  EXPECT_TRUE(HasReason("// a real reason"));
  EXPECT_FALSE(HasReason("// : -- too short /* */"));
}

}  // namespace
}  // namespace dcfs
