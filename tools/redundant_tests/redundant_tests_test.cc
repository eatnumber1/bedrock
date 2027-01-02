// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The program itself. No proof was tried: it starts processes and prints.
#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WEXITSTATUS here

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::testing::AllOf;
using ::testing::EndsWith;
using ::testing::HasSubstr;

struct Ended {
  int code = 0;
  std::string output;
};

// A checkout with one new case, S.New, beside S.Old. The code has one mistake,
// so there are two runs, and the second has none.
class OwnMistakesTest : public ::testing::Test {
 protected:
  void SetUp() override {
    for (std::string_view directory :
         {"", "/a", "/logs", "/logs/a", "/logs/a/b_test",
          "/logs/a/b_test/run_1_of_2", "/logs/a/b_test/run_2_of_2"}) {
      ASSERT_THAT(MakeDirectory(absl::StrCat(tree_, directory)), IsOk());
    }
    Write("a/b.cc", "bool F() { return true; }\n");
    Write("a/b_test.cc", "TEST(S, Old) { Old(); }\nTEST(S, New) { New(); }\n");
    Write("before", "TEST(S, Old) { Old(); }\n");
    Write("f00d", "f00d\n");
    Write("changed", "a/b_test.cc\n");
    Write("test", "//a:b_test\n");
    Write("passed", "//a:b_test   PASSED in 0.1s\n");
    Write("files", "//a:b.cc\n//a:b_test.cc\n");
    Write("logs_at", absl::StrCat(tree_, "/logs\n"));
    Write("answers",
          "git status\t0\tnothing\n"
          "git merge-base\t0\tf00d\n"
          "git diff\t0\tchanged\n"
          "git log\t0\tnothing\n"
          "git show f00d:MODULE.bazel\t0\tnothing\n"
          "git show f00d:\t0\tbefore\n"
          "query --noshow_progress --ui_event_filters=-info --output=label "
          "kind('source\t0\tfiles\n"
          " query \t0\ttest\n"
          " build \t0\tnothing\n"
          "--skip_incompatible_explicit_targets\t0\tpassed\n"
          " test \t3\tnothing\n"
          " info \t0\tlogs_at\n");
    WriteLog(2, "OK", "OK");
  }

  void Write(std::string_view file, std::string_view text) {
    ASSERT_THAT(WriteStringToFile(absl::StrCat(tree_, "/", file), text),
                IsOk());
  }

  // How the two cases ended in a run.
  void WriteLog(int run, std::string_view old_case, std::string_view new_case) {
    std::string log;
    using Case = std::pair<std::string_view, std::string_view>;
    for (auto [name, end] : {Case("Old", old_case), Case("New", new_case)}) {
      absl::StrAppend(&log, "[ RUN      ] S.", name, "\n",
                      end == "OK" ? "[       OK ]" : "[  FAILED  ]", " S.",
                      name, " (0 ms)\n");
    }
    absl::StrAppend(&log, "[==========] 2 tests ran.\n");
    Write(absl::StrCat("logs/a/b_test/run_", run, "_of_2/test.log"), log);
  }

  absl::StatusOr<Ended> RunTool(
      const std::vector<std::string> &words = {}) const {
    ASSIGN_OR_RETURN(std::string start, syscalls::getcwd());
    std::string here = absl::StrCat(start, "/tools/redundant_tests");
    std::string program = absl::StrCat(here, "/redundant_tests");
    std::vector<std::string> arguments = {program, "--base=main"};
    arguments.insert(arguments.end(), words.begin(), words.end());
    // The tree is where `bazel run` says that it was started.
    std::vector<std::pair<std::string, std::string>> environment = {
        {"PATH", here}, {"BUILD_WORKSPACE_DIRECTORY", tree_}};
    ASSIGN_OR_RETURN(ProgramRun run,
                     RunProgram(program, arguments, Capture::kOutput,
                                {.environment = environment}));
    return Ended{.code = WEXITSTATUS(run.wait_status), .output = run.output};
  }

  std::string tree_ = absl::StrCat(
      ::testing::TempDir(), "/",
      ::testing::UnitTest::GetInstance()->current_test_info()->name());
};

TEST_F(OwnMistakesTest, ACaseThatCatchesWhatTheOtherMissesIsLetThrough) {
  WriteLog(1, "OK", "FAILED");
  // With the words of a project whose Bazel is another.
  ASSERT_OK_AND_ASSIGN(Ended ended, RunTool({"--", "bazel", "--batch"}));
  EXPECT_EQ(ended.code, 0) << ended.output;
  EXPECT_THAT(ended.output, HasSubstr("mistakes planted: 1\n"));

  // A test whose only direct dependency is a testonly library is not judged.
  Write("a/helper.cc", "bool F() { return true; }\n");
  Write("files", "//a:helper.cc\n//a:b_test.cc\n");
  Write("helper", "//a:helper.cc\n");
  Write("answers",
        "git status\t0\tnothing\n"
        "git merge-base\t0\tf00d\n"
        "git diff\t0\tchanged\n"
        "git log\t0\tnothing\n"
        "git show f00d:MODULE.bazel\t0\tnothing\n"
        "git show f00d:\t0\tbefore\n"
        "query --noshow_progress --ui_event_filters=-info --output=label "
        "kind('source\t0\tfiles\n"
        "attr(testonly, 1, $libs)\t0\thelper\n"
        " query \t0\ttest\n"
        " build \t0\tnothing\n"
        "--skip_incompatible_explicit_targets\t0\tpassed\n"
        " test \t3\tnothing\n"
        " info \t0\tlogs_at\n");
  WriteLog(1, "FAILED", "FAILED");
  ASSERT_OK_AND_ASSIGN(ended, RunTool());
  EXPECT_EQ(ended.code, 0) << ended.output;
  // Said last, as one among the steps of a run that passes is easy to miss.
  EXPECT_THAT(ended.output,
              EndsWith("new cases not judged, for what the tree says of them: "
                       "1\n  not judged, as it uses no code directly: "
                       "//a:b_test\n"));
}

TEST_F(OwnMistakesTest, ACaseThatFailsWithNoMistakeIsRefused) {
  // S.New fails without a mistake too.
  WriteLog(1, "FAILED", "FAILED");
  WriteLog(2, "OK", "FAILED");
  ASSERT_OK_AND_ASSIGN(Ended ended, RunTool());
  EXPECT_EQ(ended.code, 3) << ended.output;
  EXPECT_THAT(ended.output,
              HasSubstr("S.New of //a:b_test fails, is skipped or does not run "
                        "with no mistake planted"));
}

TEST_F(OwnMistakesTest, ACaseWhoseCatchesLineIsUntrueIsRefused) {
  Write("message",
        "a: b\n\nCatches: S.New in a/b.cc: `return true` becomes "
        "`return false`; kind: none: x\n");
  Write("answers",
        "git status\t0\tnothing\n"
        "git merge-base\t0\tf00d\n"
        "git diff\t0\tchanged\n"
        "git log\t0\tmessage\n"
        "git show f00d:MODULE.bazel\t0\tnothing\n"
        "git show f00d:\t0\tbefore\n"
        "query --noshow_progress --ui_event_filters=-info --output=label "
        "kind('source\t0\tfiles\n"
        " query \t0\ttest\n"
        " build \t0\tnothing\n"
        "--skip_incompatible_explicit_targets\t0\tpassed\n"
        " test \t3\tnothing\n"
        " info \t0\tlogs_at\n");
  // S.New fails with no mistake planted, and passes with the named one.
  WriteLog(1, "OK", "OK");
  WriteLog(2, "OK", "FAILED");
  ASSERT_OK_AND_ASSIGN(Ended ended, RunTool());
  EXPECT_EQ(ended.code, 3) << ended.output;
  EXPECT_THAT(ended.output,
              HasSubstr("S.New of //a:b_test does not fail with the mistake "
                        "that its Catches line names in a/b.cc; fix: "));
}

TEST_F(OwnMistakesTest, ACaseWhoseCatchesMistakeDoesNotCompileIsRefused) {
  Write("message",
        "a: b\n\nCatches: S.New in a/b.cc: `return true` becomes "
        "`return tru`; kind: none: x\n");
  Write("errors", "a/b.cc:1:19: error: use of undeclared identifier 'tru'\n");
  // The build of the planted mistakes is the one with the error limit.
  Write("answers",
        "git status\t0\tnothing\n"
        "git merge-base\t0\tf00d\n"
        "git diff\t0\tchanged\n"
        "git log\t0\tmessage\n"
        "git show f00d:MODULE.bazel\t0\tnothing\n"
        "git show f00d:\t0\tbefore\n"
        "query --noshow_progress --ui_event_filters=-info --output=label "
        "kind('source\t0\tfiles\n"
        " query \t0\ttest\n"
        "ferror-limit\t0\tnothing\n"
        " build \t3\terrors\n"
        "--skip_incompatible_explicit_targets\t0\tpassed\n"
        " test \t3\tnothing\n"
        " info \t0\tlogs_at\n");
  WriteLog(1, "OK", "OK");
  WriteLog(2, "OK", "OK");
  ASSERT_OK_AND_ASSIGN(Ended ended, RunTool());
  EXPECT_EQ(ended.code, 3) << ended.output;
  EXPECT_THAT(ended.output,
              HasSubstr("the mistake of the Catches line of S.New does not "
                        "compile: a/b.cc:1:19: error: use of undeclared "
                        "identifier 'tru'; fix: "));
}

TEST_F(OwnMistakesTest, ACatchesLineThatNoRunTriesIsRefused) {
  Write("message",
        "a: b\n\nCatches: S.Old in a/b.cc: `return true` becomes "
        "`return false`; kind: none: x\n");
  Write("answers",
        "git status\t0\tnothing\n"
        "git merge-base\t0\tf00d\n"
        "git diff\t0\tchanged\n"
        "git log\t0\tmessage\n"
        "git show f00d:MODULE.bazel\t0\tnothing\n"
        "git show f00d:\t0\tbefore\n"
        "query --noshow_progress --ui_event_filters=-info --output=label "
        "kind('source\t0\tfiles\n"
        " query \t0\ttest\n"
        " build \t0\tnothing\n"
        "--skip_incompatible_explicit_targets\t0\tpassed\n"
        " test \t3\tnothing\n"
        " info \t0\tlogs_at\n");
  WriteLog(1, "OK", "FAILED");
  ASSERT_OK_AND_ASSIGN(Ended ended, RunTool());
  EXPECT_EQ(ended.code, 3) << ended.output;
  EXPECT_THAT(ended.output,
              HasSubstr("the Catches line of S.Old is not tried, as no case of "
                        "that name is new; fix: "));
}

TEST_F(OwnMistakesTest, ACaseThatTheOtherSubsumesIsRefused) {
  WriteLog(1, "FAILED", "FAILED");
  ASSERT_OK_AND_ASSIGN(Ended ended, RunTool());
  EXPECT_EQ(ended.code, 3);
  EXPECT_THAT(ended.output,
              HasSubstr("S.New of //a:b_test caught 1 of 1 planted mistakes, "
                        "and none that these miss (1): S.Old; fix: "));
}

TEST_F(OwnMistakesTest, ACaseThatCatchesNothingIsRefused) {
  WriteLog(1, "FAILED", "OK");
  ASSERT_OK_AND_ASSIGN(Ended ended, RunTool());
  EXPECT_EQ(ended.code, 3);
  EXPECT_THAT(
      ended.output,
      AllOf(HasSubstr("caught none of 1 planted mistakes; fix: "),
            HasSubstr(
                "`Catches: S.New in FILE: `OLD` becomes `NEW`; kind: WHAT`"),
            HasSubstr("a case that pins what the kernel does takes `Catches: "
                      "S.New pins the kernel's `FILE:FUNCTION` (Linux "
                      "vVERSION)` instead")));
}

TEST_F(OwnMistakesTest, WithoutAnAnswerThereIsNoVerdict) {
  // Of a test that a guard stopped there is none.
  Write("passed", "//a:b_test   TIMEOUT in 3600.1s\n");
  ASSERT_OK_AND_ASSIGN(Ended ended, RunTool());
  EXPECT_EQ(ended.code, 2) << ended.output;
  EXPECT_THAT(ended.output, HasSubstr("could not say"));
  EXPECT_THAT(ended.output, HasSubstr("//a:b_test (TIMEOUT)"));
  Write("answers", "");
  ASSERT_OK_AND_ASSIGN(ended, RunTool());
  EXPECT_EQ(ended.code, 2);
  EXPECT_THAT(ended.output, HasSubstr("redundant_tests: INTERNAL: git status"));
  // The fake git cannot read its answers.
  ASSERT_THAT(syscalls::unlink(absl::StrCat(tree_, "/answers")), IsOk());
  ASSERT_OK_AND_ASSIGN(ended, RunTool());
  EXPECT_EQ(ended.code, 2);
  EXPECT_THAT(ended.output, HasSubstr("NOT_FOUND"));
  // Not started by `bazel run`: no file of the range would be there to read.
  tree_.clear();
  ASSERT_OK_AND_ASSIGN(ended, RunTool());
  EXPECT_EQ(ended.code, 2);
  EXPECT_THAT(ended.output, HasSubstr("BUILD_WORKSPACE_DIRECTORY"));
}

}  // namespace
}  // namespace bedrock
