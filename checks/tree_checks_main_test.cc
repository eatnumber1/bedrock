// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The command's exit contract (checks/tree_checks_main.cc). This program is git
// too, by a link of that name: it lists the files that `listing` names.
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "bedrock/span_of.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOk;
using ::bedrock::TestArgument;
using ::bedrock::TestArgumentPath;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::StartsWith;

constexpr char kTool[] = "checks/tree_checks";
// Where the fake git finds its answer, in the directory it is linked in.
constexpr std::string_view kListing = "listing";
constexpr std::string_view kClean =
    "// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
    "int a;\n";
constexpr std::string_view kRefused =
    "// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
    "// Paranoia.\n";

class TreeChecksMainTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(git_, dcfs::ScriptNewDirectory("git"));
    ASSERT_OK_AND_ASSIGN(root_, dcfs::ScriptNewDirectory("root"));
    ASSERT_OK_AND_ASSIGN(std::string self,
                         bedrock::syscalls::readlink("/proc/self/exe"));
    ASSERT_THAT(bedrock::syscalls::symlink(self, absl::StrCat(git_, "/git")),
                IsOk());
    shared_ = absl::StrCat(root_, "-shared/docs/rules/style/shared.md");
    ASSERT_THAT(dcfs::ScriptWriteFile(shared_, "Text.\n"), IsOk());
    Add(".bazelrc",
        "# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
        "build --aspects=@bedrock//checks:defs.bzl%source_checks\n");
  }

  // Puts a file into the checkout.
  void Add(std::string_view path, std::string_view text) {
    ASSERT_THAT(dcfs::ScriptWriteFile(absl::StrCat(root_, "/", path), text),
                IsOk());
    absl::StrAppend(&listing_, "i/lf    w/lf    attr/                 \t", path,
                    std::string_view("\0", 1));
    ASSERT_THAT(
        dcfs::ScriptWriteFile(absl::StrCat(git_, "/", kListing), listing_),
        IsOk());
  }

  // The command over the checkout, as `bazel run` starts it.
  dcfs::ScriptOutcome Run(std::vector<std::string> args = {}) {
    args.insert(args.begin(),
                {absl::StrCat("--buildifier=", TestArgumentPath("buildifier")),
                 shared_});
    return RunWithRoot(root_, args);
  }

  dcfs::ScriptOutcome RunWithRoot(const std::string &root,
                                  const std::vector<std::string> &args) {
    // The coverage run reads the program's counts where LLVM_PROFILE_FILE says.
    std::vector<std::pair<std::string, std::string>> environment = {
        {"PATH", git_},
        {"BUILD_WORKSPACE_DIRECTORY", root},
        {"LLVM_PROFILE_FILE", dcfs::ScriptEnv("LLVM_PROFILE_FILE")}};
    absl::StatusOr<dcfs::ScriptOutcome> run = dcfs::RunScript(
        kTool, args, {.environment = environment, .replace_environment = true});
    if (!run.ok()) return {.exit_code = -1, .output = run.status().ToString()};
    return *std::move(run);
  }

  std::string git_;
  std::string root_;
  std::string shared_;
  std::string listing_;
};

TEST_F(TreeChecksMainTest, ACheckoutWithNothingToRefuseExitsZero) {
  Add("docs/rules/style/a.md", "[shared](shared.md)\n");
  // A module below the root is a project of its own.
  Add("nested/MODULE.bazel", "");
  Add("nested/a.cc", kRefused);
  dcfs::ScriptOutcome run = Run();
  EXPECT_EQ(run.exit_code, 0);
  EXPECT_THAT(run.output, IsEmpty());
}

// No proof, and none tried: which files Bazel gives the command is in no code
// that a prover reads.
TEST_F(TreeChecksMainTest, AProjectMayLinkTheIndexOfTheSharedRules) {
  Add("AGENTS.md",
      "[index](https://github.com/eatnumber1/bedrock/blob/main/docs/rules/"
      "index.md)\n");
  std::vector<std::string> args =
      absl::StrSplit(TestArgument("linked_rules"), ' ');
  EXPECT_EQ(Run(std::move(args)).output, "");
}

TEST_F(TreeChecksMainTest, WhatIsRefusedIsPrintedAndExitsThree) {
  Add("a.cc", kRefused);
  dcfs::ScriptOutcome run = Run();
  EXPECT_EQ(run.exit_code, 3);
  EXPECT_THAT(run.output, StartsWith("a.cc:2: says that"));
}

TEST_F(TreeChecksMainTest, TheExceptionsAreReadFromTheCheckout) {
  Add("a.cc", kRefused);
  Add("list.txt",
      "# shrink-only: bar-count\na.cc | why | confession_comments | 1\n");
  EXPECT_EQ(Run({"--exceptions=list.txt"}).exit_code, 0);
  // Without the flag, the list of the usual name.
  EXPECT_EQ(Run().exit_code, 3);
  Add("source_checks.txt",
      "# shrink-only: bar-count\na.cc | why | confession_comments | 1\n");
  EXPECT_EQ(Run().exit_code, 0);
  Add("wrong.txt", "a.cc\n");
  dcfs::ScriptOutcome wrong = Run({"--exceptions=wrong.txt"});
  EXPECT_EQ(wrong.exit_code, 2);
  EXPECT_THAT(wrong.output, HasSubstr("wrong.txt: line 1 is not `PATH"));
}

TEST_F(TreeChecksMainTest, ABazelFileThatIsNotFormattedIsRefused) {
  constexpr std::string_view kUnformatted =
      "# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
      "x = [ 'b' ]\n";
  Add("a.bzl", kUnformatted);
  Add("b.bzl",
      "# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
      "x = [\"b\"]\n");
  // Not in a module below the root.
  Add("nested/MODULE.bazel", kUnformatted);
  dcfs::ScriptOutcome run = Run();
  EXPECT_EQ(run.exit_code, 3);
  EXPECT_EQ(run.output,
            "a.bzl: is not as buildifier writes it; fix: run `bazel run "
            "@bedrock//format`; see docs/rules/style/bazel-style.md\n");
}

// No proof, and none tried: the test starts the program.
TEST_F(TreeChecksMainTest, AModuleBelowTheRootHasThePinsOfTheRoot) {
  Add("MODULE.bazel",
      "# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0\n"
      "git_override(\n    module_name = \"a\",\n    commit = \"1\",\n)\n");
  Add("nested/MODULE.bazel", "git_override(module_name = 'a', commit = '2')\n");
  dcfs::ScriptOutcome run = Run();
  EXPECT_EQ(run.exit_code, 3);
  EXPECT_THAT(run.output, StartsWith("nested/MODULE.bazel:1: overrides a "));
}

TEST_F(TreeChecksMainTest, NoVerdictExitsTwo) {
  // The fake git fails, as it has no listing.
  ASSERT_THAT(bedrock::syscalls::unlink(absl::StrCat(git_, "/", kListing)),
              IsOk());
  dcfs::ScriptOutcome no_git = Run();
  EXPECT_EQ(no_git.exit_code, 2);
  EXPECT_THAT(no_git.output, HasSubstr("git ls-files failed in "));

  Add("a.cc", kClean);
  EXPECT_EQ(Run().exit_code, 0);
  EXPECT_EQ(Run({"--exceptions=missing.txt"}).exit_code, 2);

  dcfs::ScriptOutcome no_root = RunWithRoot("", {shared_});
  EXPECT_EQ(no_root.exit_code, 2);
  EXPECT_THAT(no_root.output, HasSubstr("run this with `bazel run`"));

  dcfs::ScriptOutcome no_rule = Run({"a/b.md"});
  EXPECT_EQ(no_rule.exit_code, 2);
  EXPECT_THAT(no_rule.output, HasSubstr("a/b.md is no rule file"));
}

// What this program does as git, started with a PATH of its directory alone.
int FakeGit() {
  absl::StatusOr<std::string> listing = dcfs::ScriptReadFile(
      absl::StrCat(dcfs::ScriptEnv("PATH"), "/", kListing));
  if (!listing.ok()) {
    absl::FPrintF(stderr, "%s\n", listing.status().ToString());
    return 1;
  }
  absl::PrintF("%s", *listing);
  return 0;
}

}  // namespace
}  // namespace groundrules

// The standard library throws only on allocation failure, which this test does
// not handle (no catch).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc escapes.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  // The one place argv gets a length (bedrock/span_of.h).
  std::span<char *> argv_span =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  if (std::string_view(argv_span[0]) == "git") return groundrules::FakeGit();
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
