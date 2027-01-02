// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the Starlark is read by regular expressions, and
// crux-llvm has no stand-in for RE2.
#include "checks/style_calls.h"

#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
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

using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::StartsWith;

constexpr std::string_view kCxx = "cc_test(name = 'a', srcs = ['a.cc'])\n";
constexpr std::string_view kCall = "style_findings_here()\n";

std::string CxxAndCall() { return absl::StrCat(kCxx, kCall); }

// lint/BUILD.bazel, whose test reads the findings of `packages`, each
// `//PACKAGE`, or empty for its own.
std::string TestBuild(std::initializer_list<std::string_view> packages) {
  std::string build =
      "cc_test(name = 'other')\n"
      "style_checks_test(\n    name = 'any',\n    findings = [";
  for (std::string_view package : packages) {
    absl::StrAppend(&build, "'", package, ":style_findings',");
  }
  return absl::StrCat(build, "],\n)\n", kCall);
}

// What the check says of `files`, each of whose packages has C++, with a test
// that reads lint and `packages`.
std::vector<std::string> Style(
    SourceTree::Files files,
    std::initializer_list<std::string_view> packages = {""}) {
  files.try_emplace("lint/BUILD.bazel", TestBuild(packages));
  files.try_emplace("a.h", "");
  files.try_emplace("p/a.cc", "");
  std::vector<Refusal> refusals;
  for (TreeRefusal &refusal : StyleFindingsLast(SourceTree(std::move(files)))) {
    refusals.push_back(std::move(refusal.refusal));
  }
  return TextsOfRealRules(refusals);
}

// The same of p/BUILD.bazel with the text `build`, which the test reads.
std::vector<std::string> StyleOf(std::string_view build) {
  return Style({{"p/BUILD.bazel", std::string(build)}}, {"//p", ""});
}

TEST(StyleFindingsLast, WantsTheCallBehindTheTargets) {
  EXPECT_THAT(StyleOf(CxxAndCall()), IsEmpty());
  EXPECT_THAT(StyleOf(absl::StrCat(CxxAndCall(), "# the end\n\n")), IsEmpty());
  constexpr std::string_view kList = "proof_list_here()\n";
  EXPECT_THAT(StyleOf(absl::StrCat(CxxAndCall(), kList)), IsEmpty());
  for (std::string_view after :
       {kCxx, kCall, std::string_view("filegroup(name = 'f')\n"),
        std::string_view("x = 1\n"),
        std::string_view("proof_list_here()\nproof_list_here()\n"),
        std::string_view("cc_test()\nproof_list_here()\n")}) {
    EXPECT_THAT(StyleOf(absl::StrCat(CxxAndCall(), after)),
                ElementsAre(StartsWith("p/BUILD.bazel: style_findings_here() "
                                       "is not the last statement")))
        << after;
  }
}

TEST(StyleFindingsLast, WantsTheCallWhereATargetIs) {
  constexpr std::string_view kMacros =
      "load('@rules_cc//cc:defs.bzl', 'cc_test', mine = 'cc_binary')\n"
      "x = 1\n"
      "def my_test(name):\n    cc_test(name = name)\n"
      "def outer(name):\n    my_test(name)\n"
      "def native_one(name):\n    native.cc_library(name = name)\n"
      "def aliased(name):\n    mine(name = name)\n"
      "def group(name):\n    native.filegroup(name = name)\n";
  for (std::string_view target :
       {"cc_library()", "cc_binary()", "cc_test()", "qemu_cc_test()",
        "native.cc_test()", "my_test()", "outer()", "native_one()", "aliased()",
        "load(':my.bzl', b = 'my_test')\nb()",
        "load('@rules_cc//cc:defs.bzl', b = 'cc_test')\nb()"}) {
    EXPECT_THAT(Style({{"p/my.bzl", std::string(kMacros)},
                       {"p/BUILD.bazel", absl::StrCat(target, "\n")}}),
                ElementsAre(StartsWith("p/BUILD.bazel: declares C++ targets "
                                       "and calls no style_findings_here()")))
        << target;
  }
  for (std::string_view target : {"filegroup()", "group()", "x[0]()"}) {
    EXPECT_THAT(Style({{"p/my.bzl", std::string(kMacros)},
                       {"p/BUILD.bazel", absl::StrCat(target, "\n")}}),
                IsEmpty())
        << target;
  }
}

TEST(StyleFindingsLast, PassesOverAPackageOfCAlone) {
  EXPECT_THAT(Style({{"c/BUILD.bazel", std::string(kCxx)},
                     {"c/a.c", ""},
                     {"c/sub/BUILD.bazel", "filegroup()\n"},
                     {"c/sub/a.cc", ""}}),
              IsEmpty());
}

TEST(StyleFindingsLast, PassesOverAnotherModule) {
  EXPECT_THAT(Style({{"m/MODULE.bazel", ""},
                     {"m/BUILD.bazel", std::string(kCxx)},
                     {"m/a.cc", ""}}),
              IsEmpty());
}

TEST(StyleFindingsLast, WantsATestToReadEachPackageWithTheCall) {
  EXPECT_THAT(Style({{"p/BUILD.bazel", CxxAndCall()}}),
              ElementsAre(AllOf(StartsWith("p/BUILD.bazel: calls "
                                           "style_findings_here(), but no "),
                                HasSubstr("add //p:style_findings to"))));
  EXPECT_THAT(Style({}, {"//gone", ""}),
              ElementsAre(StartsWith("lint/BUILD.bazel: has a "
                                     "style_checks_test of "
                                     "//gone:style_findings, and")));
}

// Another file among the `findings` does not stand for its package's, and a
// test may leave them out.
TEST(StyleFindingsLast, PassesOverWhatIsNoFindings) {
  for (std::string_view arguments :
       {"findings = [':style_findings.txt']", "name = 'x'"}) {
    EXPECT_THAT(
        Style({{"lint/BUILD.bazel",
                absl::StrCat("style_checks_test(", arguments, ")\n", kCall)}}),
        ElementsAre(StartsWith("lint/BUILD.bazel: calls "
                               "style_findings_here(), but no ")))
        << arguments;
  }
}

TEST(StyleFindingsLast, RefusesAFileThatDoesNotParse) {
  EXPECT_THAT(Style({{"p/BUILD.bazel", "cc_test(\n"}}),
              ElementsAre(AllOf(StartsWith("p/BUILD.bazel: does not parse"),
                                HasSubstr("a bracket is not closed"))));
}

}  // namespace
}  // namespace groundrules
