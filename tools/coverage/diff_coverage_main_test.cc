// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The commands diff_coverage and unchanged_lines, from their arguments to their
// exit status.
//
// They use no git of the machine. This program is git too, by a link of that
// name: it prints the file `diff` of its directory for `git diff`, a commit for
// `git merge-base`, its own file of the name for `git show` and `git ls-tree`,
// and finds nothing for `git grep`. It fails if an argument is the text of its
// file `refused`.
#include <sys/types.h>

#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::dcfs::RunScript;
using ::dcfs::ScriptNewDirectory;
using ::dcfs::ScriptOutcome;
using ::dcfs::ScriptReadFile;
using ::dcfs::ScriptWriteFile;
using ::testing::FieldsAre;
using ::testing::HasSubstr;
using ::testing::StartsWith;

constexpr std::string_view kDiff =
    "--- a/lib/a.cc\n+++ b/lib/a.cc\n@@ -1,0 +2,2 @@\n+int b;\n+// c\n";
constexpr std::string_view kExemptions =
    "## Exempt changed lines\n\n| File | Text | Reason |\n|---|---|---|\n"
    "| lib/a.cc | int b; | why |\n";

// What this program does as git, in `directory`.
int FakeGit(const std::string &directory,
            const std::vector<std::string> &arguments) {
  absl::StatusOr<std::string> refused = ScriptReadFile(directory + "/refused");
  if (refused.ok() && absl::c_linear_search(arguments, *refused)) return 1;
  if (absl::c_linear_search(arguments, "merge-base")) {
    absl::PrintF("f0a4\n");
    return 0;
  }
  if (arguments[1] == "ls-tree" || arguments[1] == "show") {
    std::string name = arguments.back();
    name.erase(0, name.find(':') + 1);
    absl::StatusOr<std::string> text =
        ScriptReadFile(absl::StrCat(directory, "/", name));
    if (text.ok()) absl::PrintF("%s", arguments[1] == "show" ? *text : name);
    return 0;
  }
  if (!absl::c_linear_search(arguments, "diff")) return 1;
  // Only the directory that the test says is one.
  if (!ScriptReadFile("repository").ok()) return 0;
  absl::StatusOr<std::string> diff = ScriptReadFile(directory + "/diff");
  if (!diff.ok()) {
    absl::FPrintF(stderr, "%s\n", diff.status().ToString());
    return 2;
  }
  absl::PrintF("%s", *diff);
  return 0;
}

class CommandTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(work_, ScriptNewDirectory("work"));
    git_ = work_ + "/git-bin";
    constexpr mode_t kMode = 0755;  // chosen: which others may read.
    ASSERT_THAT(syscalls::mkdir(git_, kMode), IsOk());
    ASSERT_THAT(syscalls::mkdir(work_ + "/repo", kMode), IsOk());
    ASSERT_OK_AND_ASSIGN(std::string self,
                         syscalls::readlink("/proc/self/exe"));
    ASSERT_THAT(syscalls::symlink(self, git_ + "/git"), IsOk());
    Put("git-bin/diff", kDiff);
    Put("repo/repository", "");
    Put("repo/exempt.md", kExemptions);
    Put("repo/covered", "SF:lib/a.cc\nDA:2,1\n");
    Put("uncovered", "SF:lib/a.cc\nDA:2,0\n");
    Put("empty", "");
  }

  void Put(std::string_view path, std::string_view text) {
    ASSERT_THAT(ScriptWriteFile(absl::StrCat(work_, "/", path), text), IsOk());
  }

  // The program that the argument `program` names, with no program but the fake
  // git and with `environment`.
  ScriptOutcome Run(
      std::string_view program, const std::vector<std::string> &arguments,
      std::vector<std::pair<std::string, std::string>> environment = {}) {
    environment.emplace_back("PATH", git_);
    absl::StatusOr<ScriptOutcome> run = RunScript(
        TestArgumentPath(program), arguments, {.environment = environment});
    EXPECT_THAT(run, IsOk());
    return run.ok() ? *std::move(run) : ScriptOutcome{.exit_code = -1};
  }

  // diff_coverage as `bazel run` starts it, with what each run needs.
  ScriptOutcome Judge(std::string_view report,
                      std::vector<std::string> arguments = {}) {
    arguments.insert(arguments.begin(), {"--base=HEAD^", "--prefix=lib/",
                                         absl::StrCat("--lcov=", report)});
    return Run("diff_coverage", arguments,
               {{"BUILD_WORKSPACE_DIRECTORY", work_ + "/repo"}});
  }

  std::string work_;
  std::string git_;
};

TEST_F(CommandTest, ALineThatNoTestRunsFails) {
  EXPECT_THAT(Judge("covered"),
              FieldsAre(0,
                        "diff_coverage: ok: 1 changed lines checked, none "
                        "uncovered\n"));
  EXPECT_THAT(Judge(work_ + "/uncovered"),
              FieldsAre(1, StartsWith("lib/a.cc:2: line has no hit: int b;\n"
                                      "diff_coverage: FAIL: 1 uncovered ")));
  // The last of two options holds, but each --prefix counts.
  EXPECT_THAT(Judge(work_ + "/uncovered", {"--lcov=covered"}),
              FieldsAre(0, HasSubstr("ok: 1 changed")));
  EXPECT_THAT(Judge("covered", {"--prefix=other/"}),
              FieldsAre(0, HasSubstr("ok: 1 changed")));
}

// Unless no test measured it where it was: what the change takes out of a list
// was in it then.
// No proof: it runs the program, which crux-llvm cannot. None was tried.
TEST_F(CommandTest, AFunctionThatOnlyMovedNeedsNoHit) {
  Put("git-bin/diff",
      "diff --git a/lib/b.cc b/lib/b.cc\n--- a/lib/b.cc\n+++ b/lib/b.cc\n"
      "@@ -4 +3,0 @@\n-int F() {}\n"
      "diff --git a/lib/a.cc b/lib/a.cc\n--- a/lib/a.cc\n+++ b/lib/a.cc\n"
      "@@ -1,0 +2 @@\n+int F() {}\n");
  constexpr std::string_view kFloor = "lib/ lines 1 branches 1\n";
  constexpr std::string_view kTable =
      "## Exempt changed lines\n\n| File | Text | Reason |\n|---|---|---|\n";
  Put("repo/floor.txt", kFloor);
  Put("repo/list.md", kTable);
  auto judge = [&](std::string_view directory = "") {
    return Judge(work_ + "/uncovered",
                 {absl::StrCat("--floor=", directory, "floor.txt"),
                  absl::StrCat("--exemptions=", directory, "list.md")});
  };
  auto passes =
      FieldsAre(0, StartsWith("moved: lib/a.cc:2: F came unchanged from "
                              "lib/b.cc:4\n"));
  EXPECT_THAT(Judge(work_ + "/uncovered"), passes);
  // Neither list was there.
  EXPECT_THAT(judge(), passes);
  Put("git-bin/floor.txt", kFloor);
  Put("git-bin/list.md", kTable);
  EXPECT_THAT(judge(), passes);
  for (std::string_view refused :
       {"-U1000000", "f0a4:floor.txt", "f0a4:list.md"}) {
    Put("git-bin/refused", refused);
    EXPECT_THAT(judge(), FieldsAre(2, HasSubstr("failed"))) << refused;
  }
  Put("git-bin/refused", "nothing");
  Put("git-bin/floor.txt", absl::StrCat(kFloor, "unmeasured lib/b.cc\n"));
  EXPECT_THAT(judge(), FieldsAre(1, StartsWith("lib/a.cc:2: line has no hit")));
  Put("git-bin/floor.txt", kFloor);
  Put("git-bin/list.md",
      absl::StrCat(kTable, "| lib/b.cc | (no coverage record) | why |\n"));
  EXPECT_THAT(judge(), FieldsAre(1, StartsWith("lib/a.cc:2: line has no hit")));
  // git is asked for no list outside of the workspace: it would fail.
  for (std::string_view list : {"/repo/floor.txt", "/repo/list.md"}) {
    Put("git-bin/refused", absl::StrCat(work_, list));
    EXPECT_THAT(judge(work_ + "/repo/"), passes) << list;
  }
  Put("git-bin/list.md", "# None\n");
  EXPECT_THAT(judge(), FieldsAre(2, HasSubstr("list.md before the range")));
  Put("git-bin/floor.txt", "none\n");
  EXPECT_THAT(judge(), FieldsAre(2, HasSubstr("the floor has the line")));
}

TEST_F(CommandTest, TheListsOfTheProjectAreRead) {
  EXPECT_THAT(Judge(work_ + "/uncovered", {"--exemptions=exempt.md"}),
              FieldsAre(0, StartsWith("lib/a.cc:2: listed in exempt.md: why")));
  EXPECT_THAT(Judge(work_ + "/empty"),
              FieldsAre(1, StartsWith("lib/a.cc: no coverage record")));
  EXPECT_THAT(Judge(work_ + "/empty", {"--unmeasured=lib/a.cc"}),
              FieldsAre(0, StartsWith("lib/a.cc: no test measures it")));
  Put("repo/floor.txt", "lib/ lines 1 branches 1\nunmeasured lib/\n");
  EXPECT_THAT(Judge(work_ + "/empty", {"--floor=floor.txt"}),
              FieldsAre(0, StartsWith("lib/a.cc: no test measures it")));
  Put("wrapped", "SF:lib/a.cc\nDA:2,1\nBRDA:2,0,0,4294967295\nend_of_record\n");
  Put("repo/floor.txt", "lib/ lines 1 branches 1\nracy lib/a.cc\n");
  EXPECT_THAT(Judge(work_ + "/wrapped", {"--floor=floor.txt"}),
              FieldsAre(1, StartsWith("lib/a.cc:2: branch 0.0 was never")));
}

TEST_F(CommandTest, WithoutItsInputsThereIsNoVerdict) {
  Put("repo/bad.dat", "DA:one,two\n");
  Put("repo/bad.md", "# Nothing\n");
  std::vector<std::pair<std::vector<std::string>, std::string>> cases = {
      {{"--nonsense"}, "no such option: --nonsense"},
      {{"--base="}, "are needed"},
      {{"--lcov="}, "are needed"},
      {{"--base=--output=x"}, "cannot start with -"},
      {{"--head=-p"}, "cannot start with -"},
      {{"--lcov=none"}, "none"},
      {{"--lcov=bad.dat"}, "the line 'DA:one,two'"},
      {{"--floor=none.txt"}, "none.txt"},
      {{"--floor=bad.dat"}, "the floor has the line"},
      {{"--exemptions=none.md"}, "none.md"},
      {{"--exemptions=bad.md"}, "in bad.md"},
      {{absl::StrCat("--workspace=", work_, "/none")}, "none"},
  };
  for (const auto &[arguments, message] : cases) {
    EXPECT_THAT(Judge("covered", arguments), FieldsAre(2, HasSubstr(message)));
  }
  EXPECT_THAT(Run("diff_coverage", {"--base=HEAD^", "--lcov=covered"}),
              FieldsAre(2, HasSubstr("are needed")));
  // Not run by Bazel, and not told where the checkout is.
  EXPECT_THAT(
      Run("diff_coverage", {"--base=HEAD^", "--lcov=x", "--prefix=lib/"}),
      FieldsAre(2, HasSubstr("no workspace")));
  ASSERT_THAT(syscalls::unlink(git_ + "/diff"), IsOk());
  EXPECT_THAT(Judge("covered"), FieldsAre(2, HasSubstr("git diff failed")));
  ASSERT_THAT(syscalls::unlink(git_ + "/git"), IsOk());
  EXPECT_THAT(Judge("covered"), FieldsAre(2, HasSubstr("git")));
}

TEST_F(CommandTest, UnchangedLinesPrintsItsRows) {
  std::string workspace = absl::StrCat("--workspace=", work_, "/repo");
  EXPECT_THAT(
      Run("unchanged_lines", {workspace, "--base=HEAD^", "--head=HEAD"}),
      FieldsAre(0, "file 2 lib/a.cc\nunchanged 3 lib/a.cc\n"));
  // The current directory is no such repository.
  EXPECT_THAT(Run("unchanged_lines", {"--base=HEAD^", "--head=HEAD"}),
              FieldsAre(0, ""));
  for (const std::vector<std::string> &arguments :
       std::vector<std::vector<std::string>>{
           {"--base=HEAD^"},
           {"--head=HEAD"},
           {"--base=-p", "--head=HEAD"},
           {"--base=HEAD^", "--head=HEAD", "--lcov=x"},
           {workspace + "/none", "--base=HEAD^", "--head=HEAD"}}) {
    EXPECT_THAT(Run("unchanged_lines", arguments),
                FieldsAre(2, StartsWith("unchanged_lines: ")));
  }
}

}  // namespace
}  // namespace bedrock

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> argv_span =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  std::vector<std::string> arguments(argv_span.begin(), argv_span.end());
  if (arguments.front() == "git") {
    // The command's PATH is the fake git's directory alone.
    return bedrock::FakeGit(::dcfs::ScriptEnv("PATH"), arguments);
  }
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
