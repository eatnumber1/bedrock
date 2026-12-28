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

using ::testing::ElementsAre;
using ::testing::IsEmpty;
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
    {"absl_prefixed_status_macros", "a.cc", "  ABSL_RETURN_IF_ERROR(f());\n"},
    {"absl_std_aliases", "a.cc", "absl::string_view a;\n"},
    {"ascii_only", "a.tla", "\xff\n"},
    {"code_after_main", "a.py", "if __name__ == '__main__': a()\nb()\n"},
    {"confession_comments", "a.cc", kConfession},
    {"debug_logging", "a.cc", "  DCHECK(a);\n"},
    {"first_person_in_docs", "docs/a.md", "We do.\n"},
    {"fixed_arrays", "a.cc", "  std::vector<int> a(b);\n"},
    {"long_comment_blocks", "a.bzl",
     "#\n#\n#\n#\n#\n#\n#\n#\n#\n#\n#\na = 1\n"},
    {"long_lines", ".bazelrc",
     "build --one=1234567890 --two=1234567890 --three=1234567890 "
     "--four=1234567890 --five\n"},
    {"markdown_form", "a.md", "* a\n"},
    {"no_test_only_comments", "a.h", "// for testing\n"},
    {"node_hash_without_reason", "a.cc", "absl::node_hash_set<int> a;\n"},
    {"nodiscard_on_status", "a.cc", "[[nodiscard]] absl::Status F();\n"},
    {"python_frozen", "a.bzl", "py_library(name = 'b')\n"},
    {"repository_rules_reproducible", "a.bzl", "a = repository_rule(b)\n"},
    {"shell_in_the_tree", "a.bash", "a\n"},
    {"shrink_only_markers", "a.txt", "# a\nb\n"},
    {"split_code_spans", "a.md", "`a\nb`"},
    {"step_numbers_in_comments", "a.bzl", "# step 1.2\n"},
    {"unsafe_buffer_pragma", "a.cc",
     "#pragma clang unsafe_buffer_usage begin\n"},
    {"unseeded_random", "a.awk", "BEGIN { srand() }\n"},
    {"waiting_loops", "a.c", "while (a) sleep(1);\n"},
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
