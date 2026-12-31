// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The runs are of the pinned buildifier ($BUILDIFIER).
#include "format/bazel_files.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "checks/source_tree.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"
#include "weakens/process_runner.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::bedrock::TestArgumentPath;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

constexpr std::string_view kUnformatted = "x = [ 'b',\n'a']\n";
constexpr std::string_view kFormatted = "x = [\n    \"b\",\n    \"a\",\n]\n";

TEST(BazelFiles, AreTheBuildModuleAndBzlFiles) {
  SourceTree tree({{".bazelrc", ""},
                   {"BUILD.bazel", ""},
                   {"MODULE.bazel", ""},
                   {"MODULE.bazel.lock", ""},
                   {"a/BUILD", ""},
                   {"a/BUILDING.md", ""},
                   {"a/b.bzl", ""},
                   {"a/gone.bzl", std::nullopt},
                   {"a/testdata/b.bzl", ""},
                   {"testdata/b.bzl", ""},
                   {"x/BUILD.x", ""},
                   {"x/y.BUILD", ""}});
  EXPECT_THAT(BazelFiles(tree),
              ElementsAre("BUILD.bazel", "MODULE.bazel", "a/BUILD", "a/b.bzl",
                          "x/BUILD.x", "x/y.BUILD"));
}

class BuildifierTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(root_, dcfs::ScriptNewDirectory("root"));
  }

  void Put(std::string_view path, std::string_view text) const {
    ASSERT_THAT(dcfs::ScriptWriteFile(absl::StrCat(root_, "/", path), text),
                IsOk());
  }

  std::string root_;
  std::string buildifier_ = TestArgumentPath("buildifier");
  ProcessRunner runner_ = ProcessRunner("");
};

TEST_F(BuildifierTest, AFileIsFormattedInPlace) {
  Put("a/BUILD.bazel", kUnformatted);
  Put("b.bzl", kFormatted);
  // A configuration of the project's, which does not hold.
  Put(".buildifier.json", R"({"mode": "diff"})");
  std::vector<std::string> files = {"a/BUILD.bazel", "b.bzl"};
  EXPECT_THAT(UnformattedBazelFiles(runner_, buildifier_, root_, files),
              IsOkAndHolds(ElementsAre("a/BUILD.bazel")));
  ASSERT_THAT(FormatBazelFiles(runner_, buildifier_, root_, files), IsOk());
  EXPECT_THAT(dcfs::ScriptReadFile(absl::StrCat(root_, "/a/BUILD.bazel")),
              IsOkAndHolds(kFormatted));
  EXPECT_THAT(UnformattedBazelFiles(runner_, buildifier_, root_, files),
              IsOkAndHolds(IsEmpty()));
}

TEST_F(BuildifierTest, AFileThatDoesNotParseIsNotFormatted) {
  Put("x.bzl", "x = (\n");
  EXPECT_THAT(UnformattedBazelFiles(runner_, buildifier_, root_, {"x.bzl"}),
              IsOkAndHolds(ElementsAre("x.bzl")));
  EXPECT_THAT(FormatBazelFiles(runner_, buildifier_, root_, {"x.bzl"}),
              StatusIs(absl::StatusCode::kInternal,
                       HasSubstr("x.bzl:3:1: syntax error")));
}

TEST_F(BuildifierTest, NoFileIsNoRunAndAFailureIsAnError) {
  EXPECT_THAT(UnformattedBazelFiles(runner_, "/no/such/program", root_, {}),
              IsOkAndHolds(IsEmpty()));
  EXPECT_THAT(FormatBazelFiles(runner_, "/no/such/program", root_, {}), IsOk());
  EXPECT_THAT(UnformattedBazelFiles(runner_, buildifier_, root_, {"gone.bzl"}),
              StatusIs(absl::StatusCode::kInternal, HasSubstr("gone.bzl")));
  EXPECT_THAT(FormatBazelFiles(runner_, buildifier_, root_, {"gone.bzl"}),
              StatusIs(absl::StatusCode::kInternal, HasSubstr("gone.bzl")));
}

}  // namespace
}  // namespace groundrules
