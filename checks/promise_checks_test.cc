// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, none tried: it is of the parser of Starlark, which makes a tree of
// strings and vectors of any size, and crux has no bound for that.
#include "checks/promise_checks.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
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
    "    deps = [\"//bedrock:promise\"],\n)\n";

std::vector<std::string> Unproved(std::string_view text,
                                  std::string_view path = "x/BUILD.bazel") {
  return TextsOfRealRules(PromisesProved(path, text));
}

TEST(PromisesProvedTest, TakesALibraryAboveTheCallAndTheBadExamples) {
  EXPECT_THAT(Unproved(absl::StrCat(kLibrary, "promises_here()\n")), IsEmpty());
  EXPECT_THAT(Unproved(kLibrary, "bedrock/proof/promise_example/BUILD.bazel"),
              IsEmpty());
}

TEST(PromisesProvedTest, RefusesALibraryThatNoCallReaches) {
  for (std::string_view above : {"", "promises_here()\n"}) {
    EXPECT_THAT(
        Unproved(absl::StrCat(above, kLibrary)),
        ElementsAre(AllOf(HasSubstr("names //bedrock:promise where nothing"),
                          HasSubstr("fix: name it in the deps"))))
        << above;
  }
  EXPECT_THAT(Unproved("a_library(deps = [\"@bedrock//bedrock:promise\"])\n"),
              ElementsAre(HasSubstr("x/BUILD.bazel:1: names")));
}

TEST(PromisesProvedTest, RefusesAnotherNameForIt) {
  EXPECT_THAT(
      Unproved(
          "alias(\n    name = \"p\",\n    actual = \"//bedrock:promise\",\n"
          ")\npromises_here()\n"),
      ElementsAre(HasSubstr("x/BUILD.bazel:3: names")));
  EXPECT_THAT(Unproved("P = [\"//bedrock:promise\"]\n", "x/p.bzl"),
              ElementsAre(HasSubstr("x/p.bzl:1: names")));
}

TEST(PromisesProvedTest, PassesOverWhatHasNoHeaderAndAnotherPromise) {
  for (std::string_view rule : {"cc_test", "cc_library"}) {
    EXPECT_THAT(
        Unproved(absl::StrCat(rule, "(deps = [\"//bedrock:promise\"])\n")),
        IsEmpty());
  }
  constexpr std::string_view kShort =
      "cc_library(name = \"a\", hdrs = [], deps = [\":promise\"])\n";
  EXPECT_THAT(Unproved(kShort), IsEmpty());
  EXPECT_THAT(Unproved(kShort, "bedrock/BUILD.bazel"),
              ElementsAre(HasSubstr("bedrock/BUILD.bazel:1: names")));
}

TEST(PromisesProvedTest, RefusesAFileThatDoesNotParse) {
  EXPECT_THAT(Unproved("cc_library(deps = [\":promise\"]\n"),
              ElementsAre(HasSubstr("x/BUILD.bazel: does not parse, so its "
                                    "promises cannot be found")));
}

}  // namespace
}  // namespace groundrules
