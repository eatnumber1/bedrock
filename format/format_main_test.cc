// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The command's exit contract (format/format_main.cc). This program is git too,
// by a link of that name: it lists the files that `listing` names.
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
using ::absl_testing::IsOkAndHolds;
using ::bedrock::TestArgumentPath;
using ::testing::HasSubstr;

constexpr char kTool[] = "format/format";
// Where the fake git finds its answer, in the directory it is linked in.
constexpr std::string_view kListing = "listing";
constexpr std::string_view kUnformatted = "x = [ 'b' ]\n";
constexpr std::string_view kFormatted = "x = [\"b\"]\n";

class FormatMainTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(git_, dcfs::ScriptNewDirectory("git"));
    ASSERT_OK_AND_ASSIGN(root_, dcfs::ScriptNewDirectory("root"));
    ASSERT_OK_AND_ASSIGN(std::string self,
                         bedrock::syscalls::readlink("/proc/self/exe"));
    ASSERT_THAT(bedrock::syscalls::symlink(self, absl::StrCat(git_, "/git")),
                IsOk());
  }

  // Puts a file into the checkout.
  void Add(std::string_view path, std::string_view text) {
    ASSERT_THAT(dcfs::ScriptWriteFile(InRoot(path), text), IsOk());
    absl::StrAppend(&listing_, "i/lf    w/lf    attr/                 \t", path,
                    std::string_view("\0", 1));
    ASSERT_THAT(
        dcfs::ScriptWriteFile(absl::StrCat(git_, "/", kListing), listing_),
        IsOk());
  }

  std::string InRoot(std::string_view path) const {
    return absl::StrCat(root_, "/", path);
  }

  // The command over the checkout at `root`, as `bazel run` starts it.
  dcfs::ScriptOutcome Run(const std::string &root) const {
    std::vector<std::pair<std::string, std::string>> environment = {
        {"PATH", git_}, {"BUILD_WORKSPACE_DIRECTORY", root}};
    absl::StatusOr<dcfs::ScriptOutcome> run = dcfs::RunScript(
        kTool, {absl::StrCat("--buildifier=", TestArgumentPath("buildifier"))},
        {.environment = environment});
    if (!run.ok()) return {.exit_code = -1, .output = run.status().ToString()};
    return *std::move(run);
  }

  std::string git_;
  std::string root_;
  std::string listing_;
};

TEST_F(FormatMainTest, FormatsTheBazelFilesOfTheCheckout) {
  Add("a.bzl", kUnformatted);
  Add("b.txt", kUnformatted);
  // A module below the root is a project of its own.
  Add("nested/MODULE.bazel", kUnformatted);
  dcfs::ScriptOutcome run = Run(root_);
  EXPECT_EQ(run.exit_code, 0);
  EXPECT_EQ(run.output, "format: 1 Bazel files\n");
  EXPECT_THAT(dcfs::ScriptReadFile(InRoot("a.bzl")), IsOkAndHolds(kFormatted));
  EXPECT_THAT(dcfs::ScriptReadFile(InRoot("b.txt")),
              IsOkAndHolds(kUnformatted));
  EXPECT_THAT(dcfs::ScriptReadFile(InRoot("nested/MODULE.bazel")),
              IsOkAndHolds(kUnformatted));
}

TEST_F(FormatMainTest, AnErrorExitsTwo) {
  // The fake git fails, as it has no listing.
  dcfs::ScriptOutcome no_git = Run(root_);
  EXPECT_EQ(no_git.exit_code, 2);
  EXPECT_THAT(no_git.output, HasSubstr("git ls-files failed in "));

  Add("a.bzl", "x = (\n");
  dcfs::ScriptOutcome no_parse = Run(root_);
  EXPECT_EQ(no_parse.exit_code, 2);
  EXPECT_THAT(no_parse.output, HasSubstr("a.bzl:3:1: syntax error"));

  dcfs::ScriptOutcome no_root = Run("");
  EXPECT_EQ(no_root.exit_code, 2);
  EXPECT_THAT(no_root.output, HasSubstr("run this with `bazel run`"));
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
