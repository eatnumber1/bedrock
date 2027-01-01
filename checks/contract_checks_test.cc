// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, none tried: it is of the parser of Starlark, which makes a tree of
// strings and vectors of any size, and crux has no bound for that.
#include "checks/contract_checks.h"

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
    "    deps = [\"//bedrock:contract\"],\n)\n";

std::vector<std::string> Unproved(std::string_view text,
                                  std::string_view path = "x/BUILD.bazel") {
  return TextsOfRealRules(ContractsProved(path, text));
}

TEST(ContractsProvedTest, TakesALibraryAboveTheCallAndTheBadExamples) {
  EXPECT_THAT(Unproved(absl::StrCat(kLibrary, "contracts_here()\n")),
              IsEmpty());
  EXPECT_THAT(Unproved(kLibrary, "bedrock/proof/contract_example/BUILD.bazel"),
              IsEmpty());
}

TEST(ContractsProvedTest, RefusesALibraryThatNoCallReaches) {
  for (std::string_view above : {"", "contracts_here()\n"}) {
    EXPECT_THAT(
        Unproved(absl::StrCat(above, kLibrary)),
        ElementsAre(AllOf(HasSubstr("names //bedrock:contract where nothing"),
                          HasSubstr("fix: name it in the deps"))))
        << above;
  }
  EXPECT_THAT(Unproved("a_library(deps = [\"@bedrock//bedrock:contract\"])\n"),
              ElementsAre(HasSubstr("x/BUILD.bazel:1: names")));
}

TEST(ContractsProvedTest, RefusesAnotherNameForIt) {
  EXPECT_THAT(
      Unproved(
          "alias(\n    name = \"p\",\n    actual = \"//bedrock:contract\",\n"
          ")\ncontracts_here()\n"),
      ElementsAre(HasSubstr("x/BUILD.bazel:3: names")));
  EXPECT_THAT(Unproved("P = [\"//bedrock:contract\"]\n", "x/p.bzl"),
              ElementsAre(HasSubstr("x/p.bzl:1: names")));
}

TEST(ContractsProvedTest, PassesOverWhatHasNoHeaderAndAnotherContract) {
  for (std::string_view rule : {"cc_test", "cc_library"}) {
    EXPECT_THAT(
        Unproved(absl::StrCat(rule, "(deps = [\"//bedrock:contract\"])\n")),
        IsEmpty());
  }
  constexpr std::string_view kShort =
      "cc_library(name = \"a\", hdrs = [], deps = [\":contract\"])\n";
  EXPECT_THAT(Unproved(kShort), IsEmpty());
  EXPECT_THAT(Unproved(kShort, "bedrock/BUILD.bazel"),
              ElementsAre(HasSubstr("bedrock/BUILD.bazel:1: names")));
}

TEST(ContractsProvedTest, RefusesAFileThatDoesNotParse) {
  EXPECT_THAT(Unproved("cc_library(deps = [\":contract\"]\n"),
              ElementsAre(HasSubstr("x/BUILD.bazel: does not parse, so its "
                                    "contracts cannot be found")));
}

}  // namespace
}  // namespace groundrules
