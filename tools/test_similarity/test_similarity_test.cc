// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The program itself, both of its steps.
#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WEXITSTATUS here

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/environment.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::testing::HasSubstr;

struct Ended {
  int code = 0;
  std::string output;
};

// Runs the tool with the directory of the fake git (fake_tools_main.cc) as its
// PATH.
absl::StatusOr<Ended> RunTool(std::vector<std::string> arguments) {
  constexpr std::string_view kHere = "tools/test_similarity";
  ASSIGN_OR_RETURN(std::string start, syscalls::getcwd());
  std::string here = absl::StrCat(start, "/", kHere);
  arguments.insert(arguments.begin(), absl::StrCat(here, "/test_similarity"));
  std::vector<std::pair<std::string, std::string>> environment = {
      {"PATH", here}};
  ASSIGN_OR_RETURN(ProgramRun run,
                   RunProgram(arguments[0], arguments, Capture::kOutput,
                              {.environment = environment}));
  return Ended{.code = WEXITSTATUS(run.wait_status), .output = run.output};
}

// Two tests: big_test runs two of the three lines of small_test, and more.
class TestSimilarityTest : public ::testing::Test {
 protected:
  void SetUp() override {
    for (std::string_view directory :
         {"", "/logs", "/logs/small_test", "/logs/big_test", "/logs/other_test",
          "/tree", "/tree/lib"}) {
      ASSERT_THAT(MakeDirectory(absl::StrCat(top_, directory)), IsOk());
    }
    for (const auto &[file, text] :
         std::vector<std::pair<std::string, std::string>>{
             {"/logs/small_test/coverage.dat",
              "SF:lib/a.cc\nDA:1,1\nDA:2,1\nDA:3,1\nDA:4,1\n"},
             {"/logs/big_test/coverage.dat",
              "SF:lib/a.cc\nDA:1,1\nDA:2,1\nDA:3,1\nDA:5,1\nDA:6,1\nDA:7,1\n"
              "DA:8,1\n"},
             {"/logs/other_test/coverage.dat", "SF:lib/a.cc\nDA:9,1\n"},
             {"/tree/lib/a.cc", "0123\n"},
             {"/pairs", "//:small_test //:big_test\n"}}) {
      ASSERT_THAT(WriteStringToFile(absl::StrCat(top_, file), text), IsOk());
    }
  }

  // The verdict with a mistake that puts `replacement` in the code.
  absl::StatusOr<Ended> Plant(std::string_view replacement) {
    RETURN_IF_ERROR(WriteStringToFile(
        absl::StrCat(top_, "/mistakes"),
        absl::StrCat(R"([{"file":"lib/a.cc","line":1,"start":0,"end":1,)",
                     R"("function":"F","op":"swap","replacement":")",
                     replacement, R"("}])")));
    return RunTool({"--testlogs", absl::StrCat(top_, "/logs"), "--code=lib/",
                    absl::StrCat("--pairs=", top_, "/pairs"),
                    absl::StrCat("--mistakes=", top_, "/mistakes"),
                    absl::StrCat("--tree=", top_, "/tree"), "--", "git",
                    "test"});
  }

  std::string top_ = absl::StrCat(
      ::testing::TempDir(), "/",
      ::testing::UnitTest::GetInstance()->current_test_info()->name());
};

TEST_F(TestSimilarityTest, PrintsTheRanking) {
  std::string logs = absl::StrCat("--testlogs=", top_, "/logs");
  ASSERT_OK_AND_ASSIGN(
      Ended ended, RunTool({logs, "--code=lib/", "--smallest=1", "--least=0"}));
  EXPECT_EQ(ended.code, 0) << ended.output;
  // Lines 1 to 3 weigh log(3/2) each, and line 4 log(3).
  EXPECT_THAT(ended.output,
              HasSubstr("# 3 tests\n0.525 //:small_test //:big_test\n"));
  ASSERT_OK_AND_ASSIGN(ended, RunTool({logs, "--code=lib/", "--smallest=1"}));
  EXPECT_EQ(ended.output, "# 3 tests\n");
}

TEST_F(TestSimilarityTest, LeavesOutTheVariantsOfOneTest) {
  std::string targets = absl::StrCat(top_, "/targets");
  std::vector<std::string> arguments = {
      absl::StrCat("--testlogs=", top_, "/logs"), "--code=lib/", "--smallest=1",
      "--least=0.5", absl::StrCat("--targets=", targets)};
  // Bazel shows a source of other_test alone, so the place decides.
  constexpr std::string_view kGraph =
      "/w/BUILD.bazel:3:1: cc_test rule //:other_test\n"
      "  \"//:other_test\" -> \"//:other_test.cc\"\n";
  ASSERT_THAT(
      WriteStringToFile(
          targets,
          absl::StrCat("/w/BUILD.bazel:1:1: cc_test rule //:small_test\n"
                       "/w/BUILD.bazel:1:1: cc_test rule //:big_test\n",
                       kGraph)),
      IsOk());
  ASSERT_OK_AND_ASSIGN(Ended ended, RunTool(arguments));
  EXPECT_EQ(ended.output,
            "# 3 tests, 1 pairs of variants left out\n"
            "# variant 0.525 //:small_test //:big_test\n");
  ASSERT_THAT(
      WriteStringToFile(
          targets,
          absl::StrCat("/w/BUILD.bazel:1:1: cc_test rule //:small_test\n"
                       "/w/BUILD.bazel:2:1: cc_test rule //:big_test\n",
                       kGraph)),
      IsOk());
  ASSERT_OK_AND_ASSIGN(ended, RunTool(arguments));
  EXPECT_EQ(ended.output,
            "# 3 tests, 0 pairs of variants left out\n"
            "0.525 //:small_test //:big_test\n");
}

TEST_F(TestSimilarityTest, ComparesTheCasesOfOneProgram) {
  ASSERT_OK_AND_ASSIGN(auto environment, ReadEnvironment());
  std::vector<std::string> arguments = {
      absl::StrCat("--program=", environment["SAMPLE_CASES"]),
      absl::StrCat("--llvm_cov=", environment["LLVM_COV_PROGRAM"]),
      absl::StrCat("--llvm_profdata=", environment["LLVM_PROFDATA_PROGRAM"]),
      absl::StrCat("--scratch=", top_, "/logs"),
      "--code=tools/test_similarity/sample.h",
      "--smallest=1"};
  ASSERT_OK_AND_ASSIGN(Ended ended, RunTool(arguments));
  EXPECT_EQ(ended.code, 0);
  EXPECT_EQ(ended.output,
            "left out, as it failed here: SampleTest.Dies\n"
            "left out, as it failed here: SampleTest.Fails\n"
            "# 4 tests\n"
            "1.000 SampleTest.Three SampleTest.ThreeAgain\n");
}

TEST_F(TestSimilarityTest, SaysThatTheSmallerCaughtOneAlone) {
  ASSERT_OK_AND_ASSIGN(Ended ended, Plant("s"));
  EXPECT_EQ(ended.code, 0);
  EXPECT_THAT(ended.output,
              HasSubstr("//:small_test //:big_test: only the first caught "
                        "lib/a.cc:1 (F) swap"));
}

TEST_F(TestSimilarityTest, SaysThatTheSmallerCaughtNothingAlone) {
  ASSERT_OK_AND_ASSIGN(Ended ended, Plant("o"));
  EXPECT_EQ(ended.code, 0);
  EXPECT_THAT(ended.output,
              HasSubstr("//:small_test //:big_test: the first caught nothing "
                        "alone (both caught 0, only the second 0, neither 1)"));
}

TEST_F(TestSimilarityTest, SaysWhatItsFlagsMean) {
  ASSERT_OK_AND_ASSIGN(Ended ended, RunTool({"--help"}));
  EXPECT_THAT(ended.output, HasSubstr("usage: test_similarity --testlogs="));
  EXPECT_THAT(ended.output, HasSubstr("Compare this program's test cases."));
}

TEST_F(TestSimilarityTest, ExitsWith2WithoutAnAnswer) {
  for (const std::vector<std::string> &arguments :
       {std::vector<std::string>{},
        {"--code=lib/", "word"},
        {"--code=lib/", "--pairs=x", "--tree=x"},
        {"--code=lib/", "--program=x"},
        {"--code=lib/", "--scratch=x"},
        {"--code=lib/", "--program=x", "--scratch=x", "--jobs=0"},
        {"--code=lib/", "--program=/nonexistent", "--scratch=x"},
        {"--code=lib/", "--program=x", "--scratch=x", "--pairs=x", "--tree=x",
         "--", "git"},
        {"--code=lib/", "--testlogs=/nonexistent"},
        {"--code=lib/", absl::StrCat("--testlogs=", top_, "/logs"),
         "--targets=/nonexistent"},
        {"--code=lib/", absl::StrCat("--testlogs=", top_, "/logs"),
         absl::StrCat("--targets=", top_, "/pairs")}}) {
    ASSERT_OK_AND_ASSIGN(Ended ended, RunTool(arguments));
    EXPECT_EQ(ended.code, 2);
  }
}

}  // namespace
}  // namespace bedrock
