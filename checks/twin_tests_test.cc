// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the check parses text of any length.
#include "checks/twin_tests.h"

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
       TwinTests(SourceTree({{std::string(path), std::string(text)}}))) {
    EXPECT_EQ(refusal.path, path);
    refusals.push_back(refusal.refusal);
  }
  return TextsOfRealRules(refusals);
}

TEST(TwinTests, RefusesATestThatDiffersOnlyInWhatDoesNotChangeWhatRuns) {
  EXPECT_THAT(
      RefusalsOf("a/BUILD.bazel",
                 "cc_test(\n    name = 'a',\n    size = 'small',\n"
                 "    srcs = ['t.cc'],\n    args = ['--x'],\n)\n\n"
                 "cc_test(\n    name = 'b',\n    size = 'large',\n"
                 "    timeout = 'long',\n    args = ['--x'],\n    flaky = True,"
                 "\n    shard_count = 4,\n    srcs = ['t.cc'],\n"
                 "    tags = ['cpu:2'],\n    visibility = [':c'],\n)\n"),
      ElementsAre(StartsWith(
          "a/BUILD.bazel:8: declares b, which runs what a runs; fix: ")));
}

TEST(TwinTests, AnyOtherDifferenceMakesTwoTests) {
  for (std::string_view second :
       {"cc_test(name = 'b', srcs = ['u.cc'])",
        "cc_test(name = 'b', srcs = ['t.cc'], args = ['--x'])",
        "cc_test(name = 'b', srcs = ['t.cc', 't.cc'])",
        "cc_test(name = 'b', srcs = 't.cc')",
        "cc_test(name = 'b', srcs = ['t.cc'], tags = ['manual'])",
        "sh_test(name = 'b', srcs = ['t.cc'])",
        "cc_binary(name = 'b', srcs = ['t.cc'])"}) {
    EXPECT_THAT(
        RefusalsOf("BUILD", absl::StrCat("cc_test(name = 'a', srcs = ['t.cc'])",
                                         "\n", second, "\n")),
        IsEmpty())
        << second;
  }
}

TEST(TwinTests, PassesOverOtherFilesAndWhatDoesNotParse) {
  constexpr std::string_view kTwins =
      "cc_test(srcs = ['t.cc'])\ncc_test(srcs = ['t.cc'])\n";
  EXPECT_THAT(RefusalsOf("a.bzl", kTwins), IsEmpty());
  EXPECT_THAT(RefusalsOf("BUILD", absl::StrCat(kTwins, "f(")), IsEmpty());
  EXPECT_THAT(
      RefusalsOf("BUILD", kTwins),
      ElementsAre(StartsWith("BUILD:2: declares , which runs what  runs")));
}

}  // namespace
}  // namespace groundrules
