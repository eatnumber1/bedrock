// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the check parses text of any length.
#include "checks/module_pins.h"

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
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::StartsWith;

constexpr std::string_view kOurs =
    "git_override(module_name = 'a', commit = '1', remote = 'r')\n"
    "archive_override(module_name = 'b', urls = ['u/1', 'v/1'],\n"
    "                 sha256 = 's', patches = ['//:p'])\n"
    "single_version_override(module_name = 'c', version = '1')\n";

// The refusals where the module at t/MODULE.bazel says `text`.
std::vector<std::string> RefusalsOf(std::string_view ours,
                                    std::string_view text) {
  std::vector<Refusal> refusals;
  for (const TreeRefusal &refusal :
       ModulePins(SourceTree({{"MODULE.bazel", std::string(ours)},
                              {"t/MODULE.bazel", std::string(text)}}))) {
    EXPECT_EQ(refusal.path, "t/MODULE.bazel");
    refusals.push_back(refusal.refusal);
  }
  return TextsOfRealRules(refusals);
}

TEST(ModulePins, RefusesAnotherVersionThanTheRootHas) {
  constexpr std::string_view kOne =
      "git_override(module_name = 'a', commit = '1', remote = 'r')\n";
  for (std::string_view text : {
           "git_override(module_name = 'a', commit = '2', remote = 'r')\n",
           "git_override(module_name = 'a', commit = '1', remote = 's')\n",
           "archive_override(module_name = 'a', urls = ['u'])\n",
       }) {
    EXPECT_THAT(
        RefusalsOf(kOne, absl::StrCat("module(name = 't')\n", text)),
        ElementsAre(StartsWith("t/MODULE.bazel:2: overrides a with another")))
        << text;
  }
  EXPECT_THAT(
      RefusalsOf(kOurs,
                 "local_path_override(module_name = 'a', path = '..')\n"
                 "archive_override(module_name = 'b', sha256 = 's',\n"
                 "                 urls = ['u/1', 'v/2'])\n"
                 "single_version_override(module_name = 'c', version = '2')\n"),
      ElementsAre(StartsWith("t/MODULE.bazel:2: overrides b with"),
                  StartsWith("t/MODULE.bazel:4: overrides c with")));
}

TEST(ModulePins, RefusesAModuleWithoutAnOverrideOfTheRoot) {
  EXPECT_THAT(
      RefusalsOf(kOurs,
                 "git_override(module_name = 'a', commit = '1', remote = 'r')\n"
                 "git_override(commit = '2')\n"),
      ElementsAre(StartsWith("t/MODULE.bazel: lacks the override of b that"),
                  StartsWith("t/MODULE.bazel: lacks the override of c that")));
}

TEST(ModulePins, RefusesAnOverrideThatTheRootDoesNotHave) {
  EXPECT_THAT(RefusalsOf("module(name = 'ours')\n",
                         "git_override(module_name = 'ours', commit = '1')\n"
                         "local_path_override(module_name = 'a', path = 'a')\n"
                         "git_override(module_name = 'b', commit = '1')\n"),
              ElementsAre(StartsWith("t/MODULE.bazel:3: overrides b, which")));
  EXPECT_THAT(RefusalsOf("module()\n",
                         "git_override(module_name = 'b', commit = '1')\n"),
              ElementsAre(StartsWith("t/MODULE.bazel:1: overrides b, which")));
}

TEST(ModulePins, ACopyOrAPathOfThisMachineIsNotRefused) {
  constexpr std::string_view kCopy =
      "local_path_override(module_name = 'a', path = '..')\n"
      "archive_override(sha256 = 's', module_name = 'b',\n"
      "                 urls = ['u/1', 'v/1'], patches = ['@o//:p'])\n"
      "single_version_override(module_name = 'c', version = '1')\n";
  EXPECT_THAT(RefusalsOf(kOurs, kCopy), IsEmpty());
  // A path of the root is one of its own directory.
  EXPECT_THAT(
      RefusalsOf("local_path_override(module_name = 'd', path = 'd')\n", ""),
      IsEmpty());
}

TEST(ModulePins, RefusesAFileThatItCannotRead) {
  EXPECT_THAT(RefusalsOf(kOurs, "git_override("),
              ElementsAre(StartsWith("t/MODULE.bazel: does not parse, so")));
  std::vector<TreeRefusal> refusals =
      ModulePins(SourceTree({{"MODULE.bazel", "git_override("}}));
  EXPECT_THAT(refusals, ElementsAre(Field(&TreeRefusal::path, "MODULE.bazel")));
}

}  // namespace
}  // namespace groundrules
