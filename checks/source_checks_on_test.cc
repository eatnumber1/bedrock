// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/source_checks_on.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

std::vector<std::string> Refused(const SourceTree &tree) {
  std::vector<Refusal> refusals;
  for (TreeRefusal &found : SourceChecksOn(tree)) {
    EXPECT_EQ(found.path, ".bazelrc");
    refusals.push_back(std::move(found.refusal));
  }
  return TextsOfRealRules(refusals);
}

TEST(SourceChecksOn, TakesALineForEveryBuild) {
  for (std::string_view line :
       {"build --aspects=@bedrock//checks:defs.bzl%source_checks",
        "common --aspects=@bedrock//checks:defs.bzl%source_checks  # why",
        "build -k --aspects=//a:b.bzl%c,"
        "@bedrock//checks:defs.bzl%source_checks,//a:b.bzl%d"}) {
    EXPECT_THAT(Refused(SourceTree(
                    {{".bazelrc", "# Ours.\n" + std::string(line) + "\n"}})),
                IsEmpty())
        << line;
  }
}

constexpr char kLine[] =
    "build --aspects=@bedrock//checks:defs.bzl%source_checks\n";

// No proof, and none tried: the claim is about the text of files.
TEST(SourceChecksOn, TakesTheLineFromAFileThatIsImported) {
  EXPECT_THAT(
      Refused(SourceTree({{".bazelrc", "import %workspace%/a.bazelrc # ours\n"},
                          {"a.bazelrc", "import %workspace%/b/c.bazelrc\n"},
                          {"b/c.bazelrc", kLine}})),
      IsEmpty());
}

// A `try-import` may find no file, and then nothing is on. Two files that
// import each other are an error of Bazel's, and end here.
// No proof, and none tried: the claim is about the text of files.
TEST(SourceChecksOn, RefusesALineThatNoImportReaches) {
  for (std::string_view line :
       {"# import %workspace%/a.bazelrc", "try-import %workspace%/a.bazelrc",
        "import %workspace%/missing.bazelrc", "import %workspace%/.bazelrc"}) {
    EXPECT_THAT(Refused(SourceTree(
                    {{".bazelrc", std::string(line)}, {"a.bazelrc", kLine}})),
                ElementsAre(StartsWith(".bazelrc: ")))
        << line;
  }
}

TEST(SourceChecksOn, RefusesAProjectWithoutIt) {
  EXPECT_THAT(Refused(SourceTree({})), ElementsAre(StartsWith(".bazelrc: ")));
  for (std::string_view line :
       {"build -k", "# build --aspects=@bedrock//checks:defs.bzl%source_checks",
        "build -k # --aspects=@bedrock//checks:defs.bzl%source_checks",
        "build:ci --aspects=@bedrock//checks:defs.bzl%source_checks",
        "build --aspects=@bedrock//checks:defs.bzl%source_checks_not"}) {
    EXPECT_THAT(Refused(SourceTree({{".bazelrc", std::string(line)}})),
                ElementsAre(StartsWith(".bazelrc: ")))
        << line;
  }
}

}  // namespace
}  // namespace groundrules
