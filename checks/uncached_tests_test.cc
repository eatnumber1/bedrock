// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the check parses text of any length.
#include "checks/uncached_tests.h"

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

std::vector<std::string> RefusalsOf(std::string_view path,
                                    std::string_view text) {
  std::vector<Refusal> refusals;
  for (const TreeRefusal &refusal :
       UncachedTests(SourceTree({{std::string(path), std::string(text)}}))) {
    EXPECT_EQ(refusal.path, path);
    refusals.push_back(refusal.refusal);
  }
  return TextsOfRealRules(refusals);
}

TEST(UncachedTests, RefusesATagThatTakesATargetOutOfTheCacheOrTheSandbox) {
  for (std::string_view tag : {"exclusive", "external", "local", "no-cache",
                               "no-remote", "no-remote-cache", "no-remote-exec",
                               "no-sandbox", "requires-network"}) {
    EXPECT_THAT(RefusalsOf("a/BUILD.bazel",
                           absl::StrCat("genrule(\n    name = 'a',\n    tags = "
                                        "['manual', '",
                                        tag, "'],\n)\n")),
                ElementsAre(StartsWith(absl::StrCat(
                    "a/BUILD.bazel:3: has a target with the tag ", tag, ","))));
  }
  EXPECT_THAT(
      RefusalsOf("a.bzl",
                 "def f(tags):\n"
                 "    cc_test(tags = tags + ['local', 'external'])\n"),
      ElementsAre(StartsWith("a.bzl:2: has a target with the tag local"),
                  StartsWith("a.bzl:2: has a target with the tag "
                             "external")));
}

TEST(UncachedTests, RefusesATargetThatIsLocal) {
  EXPECT_THAT(
      RefusalsOf("a/BUILD.bazel",
                 "genrule(name = 'a',\n        local = True)\n"),
      ElementsAre(StartsWith("a/BUILD.bazel:2: has a target with `local = ")));
  EXPECT_THAT(RefusalsOf("BUILD", "genrule(name = 'a', local = False)\n"),
              IsEmpty());
}

TEST(UncachedTests, AnotherTagOrAnotherArgumentIsNotRefused) {
  EXPECT_THAT(RefusalsOf("BUILD.bazel",
                         "cc_test(name = 'local', tags = ['manual', 'cpu:2'],\n"
                         "        args = ['external'])\n"),
              IsEmpty());
  EXPECT_THAT(RefusalsOf("notes.md", "f(tags = ['local'])\n"), IsEmpty());
  EXPECT_THAT(RefusalsOf("BUILD.bazel", "f(tags = ['local'\n"), IsEmpty());
}

TEST(UncachedTests, RefusesATestThatIsGivenTheModuleFile) {
  EXPECT_THAT(RefusalsOf("BUILD", "cc_test(data = ['a', '//:MODULE.bazel'])\n"),
              ElementsAre(StartsWith("BUILD:1: gives a test MODULE.bazel")));
  for (std::string_view label : {"MODULE.bazel", ":MODULE.bazel"}) {
    std::string test = absl::StrCat("cc_test(data = ['", label, "'])\n");
    EXPECT_THAT(RefusalsOf("BUILD.bazel", test),
                ElementsAre(StartsWith("BUILD.bazel:1: gives a test MODULE")));
    EXPECT_THAT(RefusalsOf("a/BUILD.bazel", test), IsEmpty());
  }
  EXPECT_THAT(RefusalsOf("BUILD.bazel",
                         "cc_test(data = ['//:MODULE.bazel.lock'])\n"
                         "genrule(data = ['//:MODULE.bazel'])\n"),
              IsEmpty());
}

}  // namespace
}  // namespace groundrules
