// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the check parses text of any length.
#include "checks/unrun_tests.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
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

constexpr std::string_view kManual =
    "x_test(\n    name = 'a_test',\n    tags = ['manual'],\n)\n";

// The refusals of `build`, a build file, beside the file `text` at `path`.
std::vector<std::string> RefusalsOf(std::string_view build,
                                    std::string_view path,
                                    std::string_view text) {
  std::vector<Refusal> refusals;
  for (const TreeRefusal &refusal :
       UnrunTests(SourceTree({{"d/BUILD.bazel", std::string(build)},
                              {std::string(path), std::string(text)}}))) {
    EXPECT_EQ(refusal.path, "d/BUILD.bazel");
    refusals.push_back(refusal.refusal);
  }
  return TextsOfRealRules(refusals);
}

TEST(UnrunTests, RefusesAManualTestThatNothingNames) {
  for (std::string_view text :
       {"", "- run: bazel test //d:b_test\n", "- run: bazel test //d:a_tests\n",
        "- run: a_test\n"}) {
    EXPECT_THAT(RefusalsOf(kManual, "ci.yml", text),
                ElementsAre(StartsWith(
                    "d/BUILD.bazel:1: declares a_test with the tag manual")))
        << text;
  }
  // A page runs nothing.
  EXPECT_THAT(RefusalsOf(kManual, "README.md", "bazel test //d:a_test\n"),
              ElementsAre(StartsWith("d/BUILD.bazel:1: ")));
}

TEST(UnrunTests, ANameInABuildFileOrAWorkflowRunsIt) {
  for (std::string_view path :
       {"BUILD", "e/BUILD.bazel", "suites.bzl", "ci.yml", "buildbuddy.yaml"}) {
    EXPECT_THAT(RefusalsOf(kManual, path, "x = '//d:a_test'\n"), IsEmpty());
    EXPECT_THAT(RefusalsOf(kManual, path, "x = ':a_test_uml'\n"), IsEmpty());
  }
}

TEST(UnrunTests, AManualTestIsNotRunByWhatTellsOfIt) {
  for (std::string_view path : {"BUILD", "suites.bzl", "ci.yml"}) {
    EXPECT_THAT(RefusalsOf(kManual, path, "x = 1  # see :a_test\n"),
                ElementsAre(StartsWith("d/BUILD.bazel:1: ")))
        << path;
  }
  EXPECT_THAT(RefusalsOf(kManual, "suites.bzl", "# TODO: run :a_test again\n"),
              ElementsAre(StartsWith("d/BUILD.bazel:1: ")));
  EXPECT_THAT(
      RefusalsOf(kManual, "suites.bzl", "def f():\n    \"Of :a_test.\"\n"),
      ElementsAre(StartsWith("d/BUILD.bazel:1: ")));
  // It may name the test, so that is for the check of its syntax to say.
  EXPECT_THAT(RefusalsOf(kManual, "suites.bzl", "x = [':a_test'\n"), IsEmpty());
}

TEST(UnrunTests, TheTagMayBeInAConstant) {
  for (std::string_view tags :
       {"NOT_BUILT_NATIVELY", "SLOW", "['cpu:2'] + SLOW", "OF['slow']",
        "LOADED", "MADE"}) {
    std::string build =
        absl::StrCat("x_test(\n    name = 'a_test',\n    tags = ", tags, ")\n");
    EXPECT_THAT(RefusalsOf(build, "tags.bzl",
                           "SLOW = ['cpu:4', 'manual']\nBIG = ['cpu:4']\n"
                           "OF['slow'] = ['manual']\n"
                           "load(':a.bzl', LOADED = 'MADE', A = 'B')\n"
                           "MADE = ['cpu:4'] + LATER\nLATER = SLOW\n"),
                ElementsAre(StartsWith(
                    "d/BUILD.bazel:1: declares a_test with the tag manual")))
        << tags;
  }
  EXPECT_THAT(RefusalsOf("x_test(name = 'a_test', tags = BIG)\n", "tags.bzl",
                         "SLOW = ['manual']\nBIG = ['cpu:4']\n"),
              IsEmpty());
}

TEST(UnrunTests, PassesOverWhatIsNoManualTestWithAName) {
  for (std::string_view build :
       {"x_test(name = 'a_test')\n", "x_test(name = 'a', tags = ['cpu:2'])\n",
        "x_binary(name = 'a', tags = ['manual'])\n",
        "[x_test(name = n, tags = ['manual']) for n in 'ab'.elems()]\n",
        "x_test(tags = ['manual'])\n",
        "x_test(name = 'a', tags = ['manual']"}) {
    EXPECT_THAT(RefusalsOf(build, "README.md", ""), IsEmpty()) << build;
  }
}

}  // namespace
}  // namespace groundrules
