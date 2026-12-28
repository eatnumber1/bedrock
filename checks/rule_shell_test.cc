// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the check reads text with regular expressions, for
// which crux has no stand-in.
#include "checks/rule_shell.h"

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
using ::testing::SizeIs;
using ::testing::StartsWith;

std::vector<std::string> RefusedIn(std::string_view path,
                                   std::string_view text) {
  std::vector<Refusal> refusals;
  for (const TreeRefusal &refusal :
       ShellInRules(SourceTree({{std::string(path), std::string(text)}}))) {
    refusals.push_back(refusal.refusal);
  }
  return TextsOfRealRules(refusals);
}

std::vector<std::string> RefusedOf(std::string_view arguments) {
  return RefusedIn("a/BUILD.bazel",
                   absl::StrCat("genrule(name = 'a', ", arguments, ")\n"));
}

TEST(ShellInRules, RefusesACommandOfSeveralStatements) {
  for (std::string_view arguments :
       {"cmd = 'cp $< $@ && echo'", "cmd = 'set -e\\ncp $< $@'",
        "cmd = 'cp $< $@; echo'", "cmd = 'cat $< | sort > $@'",
        "cmd = 'cp $< $@ ' + '&& echo'", "cmd = 'cp %s $@; echo' % x",
        "cmd = '\\n'.join(['a', 'b'])", "cmd = 'a', cmd_bash = 'a & b'"}) {
    EXPECT_THAT(RefusedOf(arguments),
                ElementsAre(StartsWith("a/BUILD.bazel:1: has a genrule whose "
                                       "command is more than one statement")))
        << arguments;
  }
}

TEST(ShellInRules, PassesOneStatement) {
  for (std::string_view arguments :
       {R"sh(cmd = '$(location :t) "$$(a)" "|" > $@')sh", "cmd = 'a 2>&1'",
        R"sh(cmd = 'a \\\n b')sh", "cmd = COMMAND", "cmd = '''\ncp $< $@\n'''",
        "srcs = ['a;b']"}) {
    EXPECT_THAT(RefusedOf(arguments), IsEmpty()) << arguments;
  }
}

TEST(ShellInRules, RefusesATargetThatIsAScript) {
  for (std::string_view call :
       {"sh_binary", "sh_library", "sh_test", "native.sh_test"}) {
    EXPECT_THAT(RefusedIn("a/BUILD.bazel",
                          absl::StrCat("# ", call, "()\n", call, "()\n")),
                ElementsAre(StartsWith("a/BUILD.bazel:2: has a target that is "
                                       "a shell script; ")))
        << call;
  }
}

TEST(ShellInRules, RefusesRunShell) {
  EXPECT_THAT(
      RefusedIn("a.bzl",
                "def f(ctx):\n    ctx.actions.run_shell(command = 'a')"),
      ElementsAre(StartsWith("a.bzl:2: calls run_shell; ")));
  EXPECT_THAT(RefusedIn("a.bzl", "# run_shell() is not used\nrun('a')"),
              IsEmpty());
}

TEST(ShellInRules, ReadsTheBazelFilesThatParse) {
  constexpr std::string_view kTwo = "native.genrule(cmd = 'a; b')\n";
  for (std::string_view path : {"BUILD", "BUILD.bazel", "a/b.bzl"}) {
    EXPECT_THAT(RefusedIn(path, kTwo), SizeIs(1)) << path;
  }
  EXPECT_THAT(RefusedIn("a.py", kTwo), IsEmpty());
  EXPECT_THAT(RefusedIn("a.bzl", absl::StrCat("def f(:\n", kTwo)), IsEmpty());
}

}  // namespace
}  // namespace groundrules
