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
  for (std::string_view files : {R"(["f.h"])", R"(["//x:f.h"])",
                                 R"(["//y:f.h", "f.h"])", "[FILE]", "FILES"}) {
    EXPECT_THAT(Unproved(absl::StrCat("cc_library(textual_hdrs = ", files,
                                      ", deps = [\"//bedrock:guarantee\"])\n")),
                ElementsAre(HasSubstr("x/BUILD.bazel:1: names")))
        << files;
  }
  EXPECT_THAT(Unproved("cc_library(textual_hdrs = [\"//:f.h\"], "
                       "deps = [\"//bedrock:guarantee\"])\n",
                       "BUILD.bazel"),
              ElementsAre(HasSubstr("BUILD.bazel:1: names")));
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
  EXPECT_THAT(Unproved("cc_library(textual_hdrs = [\"//y:f.h\", "
                       "\"@z//y:f.h\"], "
                       "deps = [\"//bedrock:guarantee\"])\n"),
              IsEmpty());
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

}  // namespace
}  // namespace groundrules
