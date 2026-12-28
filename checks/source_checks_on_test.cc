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
