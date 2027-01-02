// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the lines are read by a regular expression, and
// crux-llvm has no stand-in for RE2.
#include "checks/repo_env_lines.h"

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

using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using ::testing::StartsWith;

std::vector<std::string> Refused(std::string_view bazelrc) {
  std::vector<Refusal> refusals;
  for (TreeRefusal &found :
       RepoEnvLines(SourceTree({{".bazelrc", std::string(bazelrc)}}))) {
    EXPECT_EQ(found.path, ".bazelrc");
    refusals.push_back(std::move(found.refusal));
  }
  return TextsOfRealRules(refusals);
}

TEST(RepoEnvLines, TakesAVariableForEveryCommand) {
  EXPECT_THAT(RepoEnvLines(SourceTree({})), IsEmpty());
  EXPECT_THAT(Refused("common --repo_env=A=1\n"
                      "common:ci -k --repo_env=B=\n"
                      "# build --repo_env=A=1\n"
                      "build -k # --repo_env=A=1\n"
                      "build --action_env=A=1\n"),
              IsEmpty());
}

TEST(RepoEnvLines, RefusesAVariableForSomeCommandsOnly) {
  for (std::string_view line :
       {"build --repo_env=A=1", "build:ci -k --repo_env=A=1  # why",
        "  build --repo_env A=1"}) {
    EXPECT_THAT(Refused(line),
                ElementsAre(AllOf(StartsWith(".bazelrc: gives `--repo_env"),
                                  HasSubstr("A=1` to `build`"))))
        << line;
  }
  EXPECT_THAT(
      Refused("build --repo_env=A=1\ncommon -k\ntest --repo_env=B=\n"),
      ElementsAre(HasSubstr("A=1` to `build`"), HasSubstr("B=` to `test`")));
  std::vector<TreeRefusal> imported =
      RepoEnvLines(SourceTree({{"a/b.bazelrc", "build --repo_env=A=1\n"}}));
  ASSERT_THAT(imported, SizeIs(1));
  EXPECT_EQ(imported[0].path, "a/b.bazelrc");
}

}  // namespace
}  // namespace groundrules
