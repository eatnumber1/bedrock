// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/source_checks.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "checks/exceptions.h"
#include "gmock/gmock.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::StartsWith;

constexpr std::string_view kConfession = "// This cannot happen.\n";

TEST(SourceChecks, RunsEachCheckOnCAndCxx) {
  for (std::string_view path : {"a.cc", "a.h", "a.c"}) {
    EXPECT_THAT(TextsOfRealRules(SourceChecks(path, kConfession)),
                ElementsAre(StartsWith(path)))
        << path;
  }
}

struct Breach {
  std::string_view check;
  std::string_view path;
  std::string_view text;  // the last line has it
};

// A breach of each check that these files have nothing else of.
constexpr auto kBreaches = std::to_array<Breach>({
    {.check = "absl_prefixed_status_macros",
     .path = "a.cc",
     .text = "  ABSL_RETURN_IF_ERROR(f());\n"},
    {.check = "absl_std_aliases",
     .path = "a.cc",
     .text = "absl::string_view a;\n"},
    {.check = "ascii_only", .path = "a.tla", .text = "\xff\n"},
    {.check = "code_after_main",
     .path = "a.py",
     .text = "if __name__ == '__main__': a()\nb()\n"},
    {.check = "confession_comments", .path = "a.cc", .text = kConfession},
    {.check = "debug_logging", .path = "a.cc", .text = "  DCHECK(a);\n"},
    {.check = "duplicate_tests",
     .path = "a_test.cc",
     .text = "TEST(A, B) { a(); }\nTEST(A, C) { a(); }\n"},
    {.check = "environment_variables",
     .path = "third_party/a/a.c",
     .text = "a = getenv(b);\n"},
    {.check = "environment_variables",
     .path = "a.bzl",
     .text = "a = b.getenv(c)\n"},
    {.check = "errno_outside_wrappers",
     .path = "a.cc",
     .text = "  return errno;\n"},
    {.check = "first_person_in_docs", .path = "docs/a.md", .text = "We do.\n"},
    {.check = "fixed_arrays",
     .path = "a.cc",
     .text = "  std::vector<int> a(b);\n"},
    {.check = "guarantees_proved",
     .path = "a/BUILD.bazel",
     .text = "a(b = '//bedrock:guarantee')\n"},
    {.check = "long_comment_blocks",
     .path = "a.bzl",
     .text = "#\n#\n#\n#\n#\n#\n#\n#\n#\n#\n#\na = 1\n"},
    {.check = "long_lines",
     .path = ".bazelrc",
     .text = "build --one=1234567890 --two=1234567890 --three=1234567890 "
             "--four=1234567890 --five\n"},
    {.check = "long_lines",
     .path = "a.bazelrc",
     .text = "build --one=1234567890 --two=1234567890 --three=1234567890 "
             "--four=1234567890 --five\n"},
    {.check = "markdown_form", .path = "a.md", .text = "* a\n"},
    {.check = "neighbour_tests",
     .path = "a_test.cc",
     .text = "TEST(A, B) { a(); EXPECT_TRUE(b); }\n"
             "TEST(A, C) { a(); EXPECT_TRUE(c); }\n"},
    {.check = "no_test_only_comments",
     .path = "a.h",
     .text = "// for testing\n"},
    {.check = "node_hash_without_reason",
     .path = "a.cc",
     .text = "absl::node_hash_set<int> a;\n"},
    {.check = "nodiscard_on_status",
     .path = "a.cc",
     .text = "[[nodiscard]] absl::Status F();\n"},
    {.check = "python_frozen",
     .path = "a.bzl",
     .text = "py_library(name = 'b')\n"},
    {.check = "repository_rules_reproducible",
     .path = "a.bzl",
     .text = "a = repository_rule(b)\n"},
    {.check = "shared_ownership_without_reason",
     .path = "a.cc",
     .text = "std::shared_ptr<int> a;\n"},
    {.check = "shell_in_the_tree", .path = "a.bash", .text = "a\n"},
    {.check = "shell_sleeps", .path = "init", .text = "sleep 1\n"},
    {.check = "shrink_only_markers", .path = "a.txt", .text = "# a\nb\n"},
    {.check = "split_code_spans", .path = "a.md", .text = "`a\nb`"},
    {.check = "step_numbers_in_comments",
     .path = "a.bzl",
     .text = "# step 1.2\n"},
    {.check = "time_verdicts",
     .path = "a_test.c",
     .text = "int F() { return clock_gettime(a, &b) - c < 5; }\n"},
    {.check = "time_verdicts",
     .path = "test/qemu/guest/a.cc",
     .text = "bool F() { return absl::Now() - c < 5; }\n"},
    {.check = "unsafe_buffer_pragma",
     .path = "a.cc",
     .text = "#pragma clang unsafe_buffer_usage begin\n"},
    {.check = "unseeded_random",
     .path = "a.awk",
     .text = "BEGIN { srand() }\n"},
    {.check = "variant_tests",
     .path = "a_test.cc",
     .text = "TEST(A, B) { a(1); }\nTEST(A, C) { a(2); }\n"},
    {.check = "wait_timeouts", .path = "a.c", .text = "poll(a, 1, ms);\n"},
    {.check = "waiting_loops", .path = "a.c", .text = "while (a) sleep(1);\n"},
});

// What lets a.py be Python at all.
Exception KnownPython() {
  return {
      .path = "a.py", .reason = "why", .check = "python_frozen", .count = 1};
}

TEST(SourceChecks, RunsEachCheckByItsName) {
  for (const auto &[check, path, text] : kBreaches) {
    EXPECT_THAT(TextsOfRealRules(SourceChecks(path, text, {KnownPython()})),
                ElementsAre(StartsWith(absl::StrCat(path, ":"))))
        << check;
    EXPECT_THAT(TextsOfRealRules(SourceChecks(path, text,
                                              {KnownPython(),
                                               {.path = std::string(path),
                                                .reason = "why",
                                                .check = std::string(check),
                                                .count = 1}})),
                IsEmpty())
        << check;
  }
}

TEST(SourceChecks, PassesOverTheFormOfWhatIsMendedElsewhere) {
  for (std::string_view path :
       {"third_party/a/a.md", "third_party/a/a.bzl", "docs/rules/style/a.md"}) {
    EXPECT_THAT(
        TextsOfRealRules(SourceChecks(
            path, absl::StrCat("a ", std::string(18, 'b'), " ",
                               std::string(18, 'c'), " ", std::string(18, 'd'),
                               " ", std::string(18, 'e'), " `f\ng`\n"))),
        IsEmpty())
        << path;
  }
}

TEST(SourceChecks, KnowsTheProductFromItsTestsAndTools) {
  constexpr std::string_view kReason = "// for testing\n";
  for (std::string_view path : {"a_test.cc", "a/testonly/b.h", "a/b_testonly.h",
                                "test/a.cc", "tools/a.cc"}) {
    EXPECT_THAT(TextsOfRealRules(SourceChecks(path, kReason)), IsEmpty())
        << path;
  }
  EXPECT_THAT(TextsOfRealRules(SourceChecks("docs/plan/a.md", "We do.\n")),
              IsEmpty());
}

TEST(SourceChecks, ReadsATestWhereTheRuleHoldsForTests) {
  EXPECT_THAT(TextsOfRealRules(SourceChecks("a_test.cc", "  DCHECK(a);\n")),
              ElementsAre(StartsWith("a_test.cc:1: ")));
}

// No proof, and none tried: what is read is found by regular expressions, and
// crux-llvm has no stand-in for RE2.
TEST(SourceChecks, ReadsOurScriptsForSleep) {
  EXPECT_THAT(TextsOfRealRules(SourceChecks("a/b.sh", "sleep 1\n")),
              Contains(StartsWith("a/b.sh:1: waits by the clock")));
  EXPECT_THAT(TextsOfRealRules(SourceChecks("third_party/b.sh", "sleep 1\n")),
              Not(Contains(HasSubstr("waits by the clock"))));
}

TEST(SourceChecks, RefusesNothingOfAFileThatNoCheckReads) {
  EXPECT_THAT(TextsOfRealRules(SourceChecks("a.md", kConfession)), IsEmpty());
}

TEST(SourceChecks, RefusesNothingOfATestOrItsData) {
  for (std::string_view path :
       {"a_test.cc", "b/a_test.c", "testdata/a.cc", "b/testdata/a.h"}) {
    EXPECT_THAT(TextsOfRealRules(SourceChecks(path, kConfession)), IsEmpty())
        << path;
  }
  EXPECT_THAT(TextsOfRealRules(SourceChecks("b/mytestdata/a.h", kConfession)),
              ElementsAre(StartsWith("b/mytestdata/a.h")));
}

TEST(SourceChecks, LeavesOutWhatTheExceptionsAllow) {
  std::vector<Exception> exceptions = {{.path = "a.cc",
                                        .reason = "why",
                                        .check = "confession_comments",
                                        .count = 1}};
  EXPECT_THAT(TextsOfRealRules(SourceChecks("a.cc", kConfession, exceptions)),
              IsEmpty());
  EXPECT_THAT(TextsOfRealRules(SourceChecks("a.cc", "int a;\n", exceptions)),
              ElementsAre(StartsWith("a.cc: breaks confession_comments 0 ")));
}

}  // namespace
}  // namespace groundrules
