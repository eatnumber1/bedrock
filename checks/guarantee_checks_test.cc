// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, none tried: it is of the parser of Starlark, which makes a tree of
// strings and vectors of any size, and crux has no bound for that.
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "checks/guarantee_checks.h"
#include "gmock/gmock.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::StartsWith;

constexpr std::string_view kLibrary =
    "cc_library(\n    name = \"f\",\n    hdrs = [\"f.h\"],\n"
    "    deps = [\"//bedrock:guarantee\"],\n)\n";

std::vector<std::string> Unproved(std::string_view text,
                                  std::string_view path = "x/BUILD.bazel") {
  return TextsOfRealRules(GuaranteesProved(path, text));
}

TEST(GuaranteesProvedTest, TakesALibraryAboveTheCallAndTheBadExamples) {
  EXPECT_THAT(Unproved(absl::StrCat(kLibrary, "guarantees_here()\n")),
              IsEmpty());
  EXPECT_THAT(Unproved(kLibrary, "bedrock/proof/guarantee_example/BUILD.bazel"),
              IsEmpty());
}

TEST(GuaranteesProvedTest, RefusesALibraryThatNoCallReaches) {
  for (std::string_view above : {"", "guarantees_here()\n"}) {
    EXPECT_THAT(
        Unproved(absl::StrCat(above, kLibrary)),
        ElementsAre(AllOf(HasSubstr("names //bedrock:guarantee where nothing"),
                          HasSubstr("fix: name it in the deps"))))
        << above;
  }
  EXPECT_THAT(Unproved("a_library(deps = [\"@bedrock//bedrock:guarantee\"])\n"),
              ElementsAre(HasSubstr("x/BUILD.bazel:1: names")));
}

TEST(GuaranteesProvedTest, RefusesAnotherNameForIt) {
  EXPECT_THAT(
      Unproved(
          "alias(\n    name = \"p\",\n    actual = \"//bedrock:guarantee\",\n"
          ")\nguarantees_here()\n"),
      ElementsAre(HasSubstr("x/BUILD.bazel:3: names")));
  EXPECT_THAT(Unproved("P = [\"//bedrock:guarantee\"]\n", "x/p.bzl"),
              ElementsAre(HasSubstr("x/p.bzl:1: names")));
}

TEST(GuaranteesProvedTest, PassesOverWhatHasNoHeaderAndAnotherGuarantee) {
  for (std::string_view rule : {"cc_test", "cc_library"}) {
    EXPECT_THAT(
        Unproved(absl::StrCat(rule, "(deps = [\"//bedrock:guarantee\"])\n")),
        IsEmpty());
  }
  constexpr std::string_view kShort =
      "cc_library(name = \"a\", hdrs = [], deps = [\":guarantee\"])\n";
  EXPECT_THAT(Unproved(kShort), IsEmpty());
  EXPECT_THAT(Unproved(kShort, "bedrock/BUILD.bazel"),
              ElementsAre(HasSubstr("bedrock/BUILD.bazel:1: names")));
}

TEST(GuaranteesProvedTest, RefusesAFileThatDoesNotParse) {
  EXPECT_THAT(Unproved("cc_library(deps = [\":guarantee\"]\n"),
              ElementsAre(HasSubstr("x/BUILD.bazel: does not parse, so its "
                                    "guarantees cannot be found")));
}

TEST(ProofListsLastTest, WantsTheCallBelowEachLibraryThatIsNotForTests) {
  auto lists = [](std::string_view text,
                  std::string_view path = "bedrock/x/BUILD.bazel") {
    return TextsOfRealRules(ProofListsLast(path, text));
  };
  auto refused = ElementsAre(
      AllOf(StartsWith("bedrock/x/BUILD.bazel: does not end with"),
            HasSubstr("fix: end it with proof_list_here() of //bedrock/proof:"
                      "proof_list.bzl, below style_findings_here()")));
  constexpr std::string_view kCall = "proof_list_here()\n";
  EXPECT_THAT(lists(absl::StrCat(kLibrary, kCall)), IsEmpty());
  EXPECT_THAT(lists(kLibrary), refused);
  EXPECT_THAT(lists(absl::StrCat(kCall, kLibrary)), refused);
  EXPECT_THAT(lists("cc_library(name = \"a\", testonly = True)\n"), IsEmpty());
  EXPECT_THAT(
      lists(absl::StrCat("package(default_testonly = True)\n", kLibrary)),
      IsEmpty());
  EXPECT_THAT(lists(absl::StrCat("package(features = [])\n", kLibrary)),
              refused);
  EXPECT_THAT(lists(absl::StrCat(kLibrary, "x = 1\n")), refused);
  EXPECT_THAT(lists(kLibrary, "x/BUILD.bazel"), IsEmpty());
  EXPECT_THAT(lists(kLibrary, "bedrock/x/libraries.bzl"), IsEmpty());
  EXPECT_THAT(lists("filegroup(name = \"f\")\n"), IsEmpty());
  EXPECT_THAT(lists("cc_library(\n"),
              ElementsAre(HasSubstr("bedrock/x/BUILD.bazel: does not parse")));
}

}  // namespace
}  // namespace groundrules
