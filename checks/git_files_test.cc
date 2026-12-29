// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The files of a checkout, over a git that answers as git 2.43.0 does.
#include "checks/git_files.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "checks/source_tree.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "weakens/command_runner.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::Key;
using ::testing::Optional;

class FixedGit : public CommandRunner {
 public:
  explicit FixedGit(CommandResult result) : result_(std::move(result)) {}

  absl::StatusOr<CommandResult> Run(
      std::span<const std::string> argv) override {
    command_ = absl::StrJoin(argv, " ");
    return result_;
  }

  const std::string &command() const ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return command_;
  }

 private:
  CommandResult result_;
  std::string command_;
};

// What `git ls-files -z --eol` prints of these lines.
std::string Entries(const std::vector<std::string_view> &lines) {
  std::string entries;
  for (std::string_view line : lines) {
    absl::StrAppend(&entries, line, std::string_view("\0", 1));
  }
  return entries;
}

TEST(ReadCheckout, ReadsEachFileThatGitLists) {
  std::string root = ::testing::TempDir();
  ASSERT_THAT(bedrock::WriteStringToFile(absl::StrCat(root, "/a b.md"), "a\n"),
              IsOk());
  FixedGit git(
      {.output = Entries({"i/lf    w/lf    attr/                 \ta b.md",
                          "i/lf    w/      attr/                 \tgone.md"})});
  ASSERT_OK_AND_ASSIGN(SourceTree tree, ReadCheckout(root, git));
  EXPECT_EQ(git.command(),
            absl::StrCat("git -C ", root,
                         " ls-files -z --cached --others --exclude-standard "
                         "--eol"));
  EXPECT_THAT(tree.files(), ElementsAre(Key("a b.md"), Key("gone.md")));
  EXPECT_THAT(tree.Text("a b.md"), Optional(std::string_view("a\n")));
  EXPECT_EQ(tree.Text("gone.md"), std::nullopt);
}

TEST(ReadCheckout, TakesGitsWordForWhatIsBinary) {
  FixedGit git(
      {.output = Entries({"i/-text w/-text attr/                 \ttracked.bin",
                          "i/      w/-text attr/                 \tnew.bin",
                          "i/none  w/none  attr/                 \tempty",
                          "i/      w/      attr/                 \tlink"})});
  ASSERT_OK_AND_ASSIGN(SourceTree tree, ReadCheckout("/nowhere", git));
  EXPECT_THAT(tree.binaries(), ElementsAre("new.bin", "tracked.bin"));
}

// The runner hands over standard error with the listing.
TEST(ReadCheckout, AWarningOfGitIsNoFile) {
  FixedGit git({.output = "warning: odd\n"});
  EXPECT_THAT(ReadCheckout("/nowhere", git),
              StatusIs(absl::StatusCode::kInternal,
                       HasSubstr("git ls-files said: warning: odd")));
}

TEST(ReadCheckout, AFailingGitIsNoEmptyTree) {
  FixedGit git({.exit_code = kGitFatal, .output = "fatal: no repository\n"});
  EXPECT_THAT(ReadCheckout("/nowhere", git),
              StatusIs(absl::StatusCode::kInternal,
                       HasSubstr("in /nowhere: fatal: no repository")));
}

}  // namespace
}  // namespace groundrules
