// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/tree_checks.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "checks/exceptions.h"
#include "checks/source_tree.h"
#include "gmock/gmock.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::StartsWith;

constexpr std::string_view kBazelrc =
    "build --aspects=@bedrock//checks:defs.bzl%source_checks\n";

// The texts of what is refused of a project with `files`, with one shared rule
// beside them.
std::vector<std::string> Refused(
    SourceTree::Files files, const std::vector<Exception> &exceptions = {}) {
  files.try_emplace(".bazelrc", kBazelrc);
  SourceTree shared({{"docs/rules/style/shared.md", "[gone](gone.md)\n"}});
  return TextsOfRealRules(
      TreeChecks(SourceTree(std::move(files)), shared, exceptions));
}

TEST(TreeChecks, RunsTheChecksOfTheTreeAndOfEachFile) {
  EXPECT_THAT(Refused({{"docs/rules/style/a.md", "[gone](gone.md)\n"},
                       {"a.cc", "// This cannot happen.\n"},
                       {"a.md", "This cannot happen.\n"}}),
              ElementsAre(StartsWith("docs/rules/style/a.md:1: links "),
                          StartsWith("a.cc:1: ")));
}

TEST(TreeChecks, RefusesAProjectThatDoesNotRunTheChecks) {
  EXPECT_THAT(Refused({{".bazelrc", ""}}),
              ElementsAre(StartsWith(".bazelrc: ")));
}

TEST(TreeChecks, ALinkMayNameASharedRule) {
  EXPECT_THAT(Refused({{"docs/rules/style/a.md", "[shared](shared.md)\n"}}),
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
