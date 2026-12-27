// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs the program tidy_config_maker. What the configuration holds is
// query_files_test's.
#include <sys/wait.h>

#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/environment.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/style/tidy_output.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::testing::AllOf;
using ::testing::Eq;
using ::testing::HasSubstr;

class TidyConfigMakerTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(std::string directory,
                         MakeTempDirectory(testing::TempDir(), "tidy_config"));
    tidy_ = absl::StrCat(directory, "/clang-tidy");
    names_ = absl::StrCat(directory, "/names.txt");
    query_ = absl::StrCat(directory, "/banned_std.query");
    ASSERT_THAT(
        WriteStringToFile(
            tidy_,
            absl::StrCat(
                "Checks: >\n  -*,\n  misc-*\n",
                "HeaderFilterRegex: '.*'\nExcludeHeaderFilterRegex: '^(\\./)?",
                kNotOurDirectories, "|^/'\n")),
        IsOk());
    ASSERT_THAT(WriteStringToFile(names_, "open\n"), IsOk());
    ASSERT_THAT(WriteStringToFile(query_, "match x().bind(\"banned_std\")\n"),
                IsOk());
  }

  static absl::StatusOr<ProgramRun> Run(const std::vector<std::string> &args) {
    absl::flat_hash_map<std::string, std::string> environment;
    ASSIGN_OR_RETURN(environment, ReadEnvironment());
    std::vector<std::string> argv = {environment["TIDY_CONFIG_MAKER"]};
    argv.insert(argv.end(), args.begin(), args.end());
    return RunProgram(argv.front(), argv, Capture::kOutput);
  }

  std::string tidy_;
  std::string names_;
  std::string query_;
  std::string namespaces_ = "dcfs,bedrock";
};

TEST_F(TidyConfigMakerTest, PrintsTheConfiguration) {
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       Run({tidy_, names_, namespaces_, query_}));
  EXPECT_THAT(WEXITSTATUS(run.wait_status), Eq(0));
  EXPECT_THAT(run.output, AllOf(HasSubstr("  - Name: banned-std\n"),
                                HasSubstr("hasAnyName(\"open\")"),
                                HasSubstr("hasAnyName(\"::dcfs\", "
                                          "\"::bedrock\")")));
}

TEST_F(TidyConfigMakerTest, WithoutAMatcherItSaysHowToRunIt) {
  ASSERT_OK_AND_ASSIGN(ProgramRun run, Run({tidy_, names_, namespaces_}));
  EXPECT_THAT(WEXITSTATUS(run.wait_status), Eq(1));
  EXPECT_THAT(run.output, HasSubstr("usage: tidy_config_maker"));
}

TEST_F(TidyConfigMakerTest, AFileThatIsNotThereIsAnError) {
  constexpr std::string_view kAbsent = "/no/such/file";
  for (const std::vector<std::string> &args :
       {std::vector<std::string>{std::string(kAbsent), names_, namespaces_,
                                 query_},
        std::vector<std::string>{tidy_, std::string(kAbsent), namespaces_,
                                 query_},
        std::vector<std::string>{tidy_, names_, namespaces_,
                                 std::string(kAbsent)}}) {
    ASSERT_OK_AND_ASSIGN(ProgramRun run, Run(args));
    EXPECT_THAT(WEXITSTATUS(run.wait_status), Eq(1));
    EXPECT_THAT(run.output, HasSubstr("tidy_config_maker: NOT_FOUND"));
  }
}

TEST_F(TidyConfigMakerTest, AMatcherThatIsNoCheckIsRefused) {
  ASSERT_THAT(WriteStringToFile(query_, "let a b()\n"), IsOk());
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       Run({tidy_, names_, namespaces_, query_}));
  EXPECT_THAT(WEXITSTATUS(run.wait_status), Eq(1));
  EXPECT_THAT(run.output, HasSubstr("banned_std.query has no `match`"));
}

TEST_F(TidyConfigMakerTest, AProjectWithNoNamespaceIsRefused) {
  ASSERT_OK_AND_ASSIGN(ProgramRun run, Run({tidy_, names_, "", query_}));
  EXPECT_THAT(WEXITSTATUS(run.wait_status), Eq(1));
  EXPECT_THAT(run.output, HasSubstr("the project has no namespace"));
}

TEST_F(TidyConfigMakerTest, AConfigurationForOtherHeadersIsRefused) {
  ASSERT_THAT(WriteStringToFile(tidy_, "Checks: >\n  -*,\n  misc-*\n"), IsOk());
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       Run({tidy_, names_, namespaces_, query_}));
  EXPECT_THAT(WEXITSTATUS(run.wait_status), Eq(1));
  EXPECT_THAT(run.output, HasSubstr("HeaderFilterRegex"));
}

}  // namespace
}  // namespace dcfs
