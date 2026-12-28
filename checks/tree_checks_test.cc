// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/tree_checks.h"

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "checks/exceptions.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "gmock/gmock.h"
#include "groundrules/refusal.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::StartsWith;

constexpr std::string_view kLicence =
    "# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n";
constexpr std::string_view kCxxLicence =
    "// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n";
constexpr std::string_view kAspect =
    "build --aspects=@bedrock//checks:defs.bzl%source_checks\n";

// The texts of what is refused of a project with `files`, with one shared rule
// beside them.
std::vector<std::string> Refused(SourceTree::Files files,
                                 const std::vector<Exception> &exceptions = {},
                                 std::vector<ProgramCheck> programs = {}) {
  files.try_emplace(".bazelrc", absl::StrCat(kLicence, kAspect));
  SourceTree shared({{"docs/rules/style/shared.md", "[gone](gone.md)\n"}});
  return TextsOfRealRules(TreeChecks(SourceTree(std::move(files)), shared,
                                     exceptions, std::move(programs)));
}

TEST(TreeChecks, RunsTheChecksOfTheTreeAndOfEachFile) {
  EXPECT_THAT(Refused({{"docs/rules/style/a.md", "[gone](gone.md)\n"},
                       {"a.cc", absl::StrCat(kCxxLicence, "DCHECK(a);\n")},
                       {"a.md", "This cannot happen.\n"}}),
              ElementsAre(StartsWith("docs/rules/style/a.md:1: links "),
                          StartsWith("a.cc:2: ")));
}

// No proof, and none tried: it runs every check on a tree, most of them by
// regular expressions, and crux-llvm has no stand-in for RE2.
TEST(TreeChecks, RefusesABinaryFileThatHasNoRow) {
  auto refused = [](const std::vector<Exception> &exceptions) {
    SourceTree tree({{".bazelrc", absl::StrCat(kLicence, kAspect)},
                     {"blob/x.bin", std::string("\0\xff", 2)}},
                    {"blob/x.bin"});
    return TextsOfRealRules(TreeChecks(tree, SourceTree({}), exceptions, {}));
  };
  EXPECT_THAT(refused({}),
              ElementsAre(StartsWith("blob/x.bin: is a binary file")));
  EXPECT_THAT(refused({{.path = "blob/x.bin",
                        .reason = "russ, 2026-12-28",
                        .check = "binary_files",
                        .count = 1}}),
              IsEmpty());
}

struct Breach {
  std::string_view check;
  std::string_view path;
  std::string_view text;
};

// A breach of each check of the tree that these files have nothing else of.
constexpr auto kBreaches = std::to_array<Breach>({
    {.check = "comment_names",
     .path = "a.cc",
     .text = "// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
             "// GoneThing.\n"},
    {.check = "cited_files", .path = "a.md", .text = "See docs/gone.md.\n"},
    {.check = "explicit_test_tier",
     .path = "BUILD.bazel",
     .text = "# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
             "build_test(name = 'a')\n"},
    {.check = "fail_takes_refusals",
     .path = "a/refusals.bzl",
     .text = "# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
             "fail('x')\n"},
    {.check = "kernel_citation_form",
     .path = "a.md",
     .text = "It is at mm/filemap.c:1.\n"},
    {.check = "no_testonly_friends",
     .path = "a.h",
     .text = "// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
             "class A { friend void F(); };\n"},
    {.check = "refusal_clause",
     .path = "a/refusals.bzl",
     .text = "# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
             "def x_refusal():\n    return 'raw'\n"},
    {.check = "repo_line_citations",
     .path = "a.md",
     .text = "It is at a.md:1.\n"},
    {.check = "rule_links",
     .path = "docs/rules/style/a.md",
     .text = "[gone](gone.md)\n"},
    {.check = "shell_in_rules",
     .path = "a.bzl",
     .text = "# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
             "genrule(cmd = 'a; b')\n"},
    {.check = "spdx_licenses", .path = "a.cc", .text = "int a;\n"},
    {.check = "style_findings_last",
     .path = "BUILD.bazel",
     .text = "# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
             "cc_library()\n"},
    {.check = "third_party_readmes", .path = "third_party/a/b", .text = ""},
    {.check = "totw_citations",
     .path = "a.md",
     .text = "See TotW #"
             "9999.\n"},
    {.check = "twin_tests",
     .path = "BUILD.bazel",
     .text = "# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
             "some_test(size = 'small', timeout = 'short')\n"
             "some_test(size = 'small', timeout = 'long')\n"},
    {.check = "uncached_tests",
     .path = "BUILD.bazel",
     .text = "# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
             "genrule(tags = ['local'])\n"},
    {.check = "unrun_tests",
     .path = "BUILD.bazel",
     .text = "# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
             "some_test(name = 'a', size = 'small', timeout = 'short',\n"
             "          tags = ['manual'])\n"},
    {.check = "warning_suppressions",
     .path = "a.cc",
     .text = "// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
             "#pragma GCC system_header\n"},
});

TEST(TreeChecks, RunsEachCheckByItsName) {
  for (const auto &[check, path, text] : kBreaches) {
    SourceTree::Files files = {
        {std::string(path), std::string(text)},
        {"b_test.h", absl::StrCat(kCxxLicence, "void F();\n")}};
    EXPECT_THAT(Refused(files),
                ElementsAre(StartsWith(absl::StrCat(path, ":"))))
        << check;
    EXPECT_THAT(Refused(files, {{.path = std::string(path),
                                 .reason = "why",
                                 .check = std::string(check),
                                 .count = 1}}),
                IsEmpty())
        << check;
  }
}

TEST(TreeChecks, RefusesAProjectThatDoesNotRunTheChecks) {
  EXPECT_THAT(Refused({{".bazelrc", std::string(kLicence)}}),
              ElementsAre(StartsWith(".bazelrc: ")));
}

TEST(TreeChecks, ALinkMayNameASharedRule) {
  EXPECT_THAT(Refused({{"docs/rules/style/a.md", "[shared](shared.md)\n"}}),
              IsEmpty());
}

// No proof, and none tried: as above.
TEST(TreeChecks, APageMayNameAFileOfAModuleBelow) {
  SourceTree tree({{".bazelrc", absl::StrCat(kLicence, kAspect)},
                   {"tools/b.md", "See tools/example/MODULE.bazel.\n"}},
                  {}, {"tools/example/MODULE.bazel"});
  EXPECT_THAT(TextsOfRealRules(TreeChecks(tree, SourceTree({}), {}, {})),
              IsEmpty());
}

TEST(TreeChecks, LeavesOutWhatTheExceptionsAllow) {
  Exception links = {.path = "docs/rules/style/a.md",
                     .reason = "why",
                     .check = "rule_links",
                     .count = 1};
  EXPECT_THAT(
      Refused({{"docs/rules/style/a.md", "[gone](gone.md)\n"}}, {links}),
      IsEmpty());
  // A row that nothing needs any longer.
  EXPECT_THAT(Refused({{"docs/rules/style/a.md", "Text.\n"}}, {links}),
              ElementsAre(StartsWith(
                  "docs/rules/style/a.md: breaks rule_links 0 time(s)")));
}

TEST(TreeChecks, TheExceptionsHoldForWhatAProgramFoundToo) {
  auto found = [](std::string_view path) {
    return TreeRefusal{
        .path = std::string(path),
        .refusal = Refusal(Phrase::About(path, "is wrong"), Phrase("mend it"),
                           Rule("docs/rules/style/bazel-style.md"))};
  };
  Exception old = {
      .path = "old.bzl", .reason = "why", .check = "bazel_format", .count = 1};
  std::string text(kLicence);
  EXPECT_THAT(Refused({{"new.bzl", text}, {"old.bzl", text}}, {old},
                      {{.name = "bazel_format",
                        .refusals = {found("new.bzl"), found("old.bzl")}}}),
              ElementsAre(StartsWith("new.bzl: is wrong")));
}

TEST(TreeChecks, AnExceptionNamesAFile) {
  EXPECT_THAT(
      Refused(
          {},
          {{.path = "gone.cc",
            .reason = "why",
            .check = "confession_comments",
            .count = 1},
           {.path = "*", .reason = "why", .check = "rule_links", .count = 1}}),
      ElementsAre(StartsWith("gone.cc: is in the list of exceptions, for "
                             "confession_comments, and is no file")));
}

}  // namespace
}  // namespace groundrules
