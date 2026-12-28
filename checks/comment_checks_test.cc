// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/comment_checks.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::AllOf;
using ::testing::Contains;
using ::testing::Each;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using ::testing::StartsWith;

// How many lines a comment above code may have.
constexpr int kLimit = 10;

std::string Times(int count, std::string_view text) {
  std::string repeated;
  for (int i = 0; i < count; ++i) absl::StrAppend(&repeated, text);
  return repeated;
}

using Files = std::vector<std::pair<std::string, std::string>>;

TEST(LongCommentBlocks, RefusesMoreThanTenLinesAboveCode) {
  std::string star =
      absl::StrCat("/*\n", Times(kLimit, " * c\n"), " */\nint x;\n");
  std::string hash = Times(kLimit + 1, "# c\n");
  for (const auto &[path, text] :
       Files{{"a/a.cc", absl::StrCat(Times(kLimit + 1, "// c\n"), "int x;\n")},
             {"a/a.h", star},
             {"a/a.c", star},
             {"a/a.py", absl::StrCat(hash, "def f():\n    pass\n")},
             {"a/a.sh", absl::StrCat(hash, "set -eu\n")},
             {"a/BUILD.bazel", absl::StrCat(hash, "py_test(name = 'a')\n")}}) {
    EXPECT_THAT(TextsOfRealRules(LongCommentBlocks(path, text)),
                ElementsAre(AllOf(StartsWith(absl::StrCat(path, ":1")),
                                  HasSubstr("has a comment of 1"))));
  }
}

TEST(LongCommentBlocks, PassesOverABlockThatIsShortOrStandsAlone) {
  std::string half = Times(kLimit - 1, "// c\n");
  for (const auto &[path, text] :
       Files{{"ten.cc", absl::StrCat(Times(kLimit, "// c\n"), "int x;\n")},
             {"detached.cc", absl::StrCat(Times(25, "// c\n"), "\nint x;\n")},
             {"eof.cc", absl::StrCat("int x;\n", Times(25, "// c\n"))},
             {"split.cc", absl::StrCat(half, "int x;\n", half, "int y;\n")},
             {"trailing.cc",
              absl::StrCat(Times(12, "int a;  // c\n"), "int x;\n")}}) {
    EXPECT_THAT(TextsOfRealRules(LongCommentBlocks(path, text)), IsEmpty())
        << path;
  }
}

TEST(LongCommentBlocks, DoesNotCountAShebangNorALicence) {
  std::string head =
      absl::StrCat("#", "!/bin/sh\n# SPDX-License-Identifier: X\n");
  EXPECT_THAT(
      TextsOfRealRules(LongCommentBlocks(
          "a.sh", absl::StrCat(head, Times(kLimit, "# c\n"), "set -eu\n"))),
      IsEmpty());
  EXPECT_THAT(
      TextsOfRealRules(LongCommentBlocks(
          "a.sh", absl::StrCat(head, Times(kLimit + 1, "# c\n"), "set -eu\n"))),
      SizeIs(1));
}

TEST(LongCommentBlocks, AllowsTwentyLinesThatAreMostlyCitations) {
  auto check = [](std::string_view comment) {
    return TextsOfRealRules(
        LongCommentBlocks("a.cc", absl::StrCat(comment, "int x;\n")));
  };
  for (std::string_view cited :
       {"// fs/ext4/namei.c:7\n", "// fs/ext4/namei.c:ext4_rename\n"}) {
    EXPECT_THAT(check(Times(20, cited)), IsEmpty()) << cited;
    EXPECT_THAT(check(absl::StrCat("// Linux v7.3-rc4\n", Times(12, cited),
                                   Times(4, "// why\n"))),
                IsEmpty())
        << cited;
    EXPECT_THAT(check(Times(21, cited)), SizeIs(1)) << cited;
  }
  EXPECT_THAT(check(Times(20, "// c\n")), SizeIs(1));
}

TEST(LongCommentBlocks, RefusesEachBlockOnce) {
  constexpr int kLines = 30;  // over the ten of any comment
  std::string block = absl::StrCat(Times(kLines, "// c\n"), "int x;\n");
  EXPECT_THAT(TextsOfRealRules(LongCommentBlocks("a.cc", Times(2, block))),
              ElementsAre(StartsWith("a.cc:31: "), StartsWith("a.cc:62: ")));
}

TEST(NoTestOnlyComments, RefusesTestsAsAReason) {
  EXPECT_THAT(TextsOfRealRules(NoTestOnlyComments("a/c.h",
                                                  R"src(
int a;  // they nest only in tests
/* A knob
 * for tests of the command line. */
// test-only
// for testing
// fortest
// so that a test can reach it
// IF NOT EXISTS: a test that makes a v2 database
void f_for_test();
// for the test suite and for a unit test, for tests
)src")),
              AllOf(SizeIs(9), Each(HasSubstr("gives tests as the reason")),
                    Contains(StartsWith("a/c.h:2: ")),
                    Contains(StartsWith("a/c.h:4: "))));
}

TEST(NoTestOnlyComments, PassesOverSentencesAboutTheSuite) {
  EXPECT_THAT(TextsOfRealRules(NoTestOnlyComments(
                  "a/e.h",
                  "// Run for the test suite by CI.\n"
                  "// The testonly builds install the recorder.\n")),
              IsEmpty());
}

TEST(StepNumbersInComments, RefusesOneInEachLanguage) {
  for (const auto &[path, text] :
       Files{{"a/a.cc", "// Added for step 23.2.\n"},
             {"a/a.h", "/* Step 12.24b: why. */\n"},
             {"a/a.c", "/* step 3.1 */\n"},
             {"a/a.py", "x = 1  # steps 7.8 and 7.9\n"},
             {"a/a.sh", "echo hi  # plan step 25.45\n"},
             {"a/a.bzl", "# step 3.1\n"},
             {"a/BUILD.bazel", "# step 3.1\n"},
             {"a/BUILD", "# step 3.1\n"}}) {
    EXPECT_THAT(TextsOfRealRules(StepNumbersInComments(path, text)),
                ElementsAre(StartsWith(absl::StrCat(path, ":1: names a step"))))
        << path;
  }
}

TEST(StepNumbersInComments, RefusesEachLineOfABlock) {
  EXPECT_THAT(TextsOfRealRules(StepNumbersInComments(
                  "a.cc", "/* One\n * step 1.2\n * and step 3.4 */\n")),
              ElementsAre(StartsWith("a.cc:2: "), StartsWith("a.cc:3: ")));
}

TEST(StepNumbersInComments, PassesOverWhatIsNoComment) {
  for (const auto &[path, text] :
       Files{{"a.cc", R"src(const char *k = "step 23.2 // not a comment";
int step = 1.2;
)src"},
             {"a.py", R"src("""Module docstring, step 25.45."""
X = "# step 1.2"
)src"},
             {"a.sh", R"src(echo "# step 1.2" $#
)src"}}) {
    EXPECT_THAT(TextsOfRealRules(StepNumbersInComments(path, text)), IsEmpty())
        << path;
  }
}

TEST(StepNumbersInComments, PassesOverOtherNumbers) {
  EXPECT_THAT(TextsOfRealRules(StepNumbersInComments(
                  "a.cc",
                  "// Linux 6.12 step 3 of the protocol, at 1.5x.\n"
                  "// Phase 9 and the 3.2 release.\n")),
              IsEmpty());
}

}  // namespace
}  // namespace groundrules
