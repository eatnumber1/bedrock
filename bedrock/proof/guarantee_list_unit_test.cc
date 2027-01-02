// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof: crux cannot run RE2, which reads the module, as dcfs's proofs of
// its parsers have shown, nor start a program. Not tried again for this.
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/proof/guarantee_list.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;

TEST(FunctionsDefinedInTest, AreThoseThatNoOtherFileMayDefine) {
  constexpr std::string_view kModule = R"(@table = constant i32 1

define dso_local noundef i32 @_Z1fi(i32 noundef %0) #0 {
  %2 = call i32 @called(i32 %0)
}

define void @"in quotes"(ptr sret({ i32 }) %0) {
}

define linkonce_odr i32 @_Z6inlinei(i32 %0) comdat {
}

define weak_odr void @_Z8templateIiEvv() comdat {
}

define internal fastcc void @_ZL5ownv() {
}

declare i32 @called(i32)
)";
  EXPECT_THAT(FunctionsDefinedIn(kModule),
              ElementsAre("\"in quotes\"", "_Z1fi"));
}

TEST(GlobalsReachedFromTest, AreThoseThatAnyFunctionBelowNames) {
  constexpr std::string_view kModule =
      R"(@_Z5count = dso_local global i32 0, align 4
@_Z5other = internal unnamed_addr global i32 0, align 4
@_Z5table = internal constant [1 x ptr] [ptr @below], align 8
@_ZL5limit = constant i32 7, align 4
@counter = thread_local global i32 0, align 4
@stderr = external global ptr, align 8
@proof_memchr_memo = global i32 0, align 4
@proof_state = global i32 0, align 4
@of_another_file = external global i32, align 4
@_ZZN4absl5NowEvE4last = internal global i64 0, align 8

define i32 @f(i32 %0) {
  %2 = load ptr, ptr @_Z5table, align 8
  %3 = call i32 %2(ptr @stderr, ptr @proof_memchr_memo, ptr @_ZL5limit)

4:
  %5 = load i64, ptr @_ZZN4absl5NowEvE4last, align 8
}

define internal i32 @below(ptr %0) {
  store i32 1, ptr @_Z5count, align 4
  store i32 1, ptr @counter, align 4
  store i32 1, ptr @proof_state, align 4
  store i32 1, ptr @of_another_file, align 4
  %2 = load ptr, ptr @_Z5table, align 8
}

define void @g() {
  store i32 1, ptr @_Z5other, align 4
}
)";
  EXPECT_THAT(GlobalsReachedFrom("f", kModule),
              IsOkAndHolds(ElementsAre("_Z5count", "counter", "of_another_file",
                                       "proof_state")));
  EXPECT_THAT(GlobalsReachedFrom("in_line", kModule),
              StatusIs(absl::StatusCode::kNotFound));
}

TEST(GuaranteeListTest, SaysOfEachWhatIsNotProved) {
  EXPECT_EQ(GuaranteeList({.defined = {"f", "g", "h"},
                           .guaranteed = {"g", "in_line"},
                           .globals = {"count"}}),
            "proved g\n"
            "proved in_line\n"
            "no guarantee f\n"
            "no guarantee h\n"
            "global count\n");
}

TEST(GuaranteeListTest, TheProgramListsAllFilesOfALibraryOrSaysWhyNot) {
  std::string program = TestArgument("guarantee_list");
  std::string first = absl::StrCat(testing::TempDir(), "/first.ll");
  std::string second = absl::StrCat(testing::TempDir(), "/second.ll");
  std::string stand_ins = absl::StrCat(testing::TempDir(), "/stand_ins.ll");
  std::string module = absl::StrCat(testing::TempDir(), "/module.ll");
  std::string output = absl::StrCat(testing::TempDir(), "/list.txt");
  ASSERT_THAT(WriteStringToFile(module,
                                "@count = global i32 0\n"
                                "define i32 @g(i32 %0) {\n"
                                "  store i32 1, ptr @count\n"),
              IsOk());
  ASSERT_THAT(WriteStringToFile(first, "define i32 @f(i32 %0) {"), IsOk());
  ASSERT_THAT(WriteStringToFile(second, "define i32 @g(i32 %0) {"), IsOk());
  ASSERT_THAT(WriteStringToFile(
                  stand_ins,
                  "@_ZN7bedrock10StandInForIXadL_Z1gEEE6kNamesE = constant %n "
                  "{ ptr @g, ptr @other }, align 8\n"),
              IsOk());
  std::vector<std::string> argv = {program,
                                   "--output=" + output,
                                   "--stand_ins=" + stand_ins,
                                   "--module=" + module,
                                   "--entry=g",
                                   first,
                                   second};
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunProgram(program, argv, Capture::kOutput));
  EXPECT_EQ(run.wait_status, 0) << run.output;
  EXPECT_THAT(ReadFileToString(output),
              IsOkAndHolds("proved g\nno guarantee f\nglobal count\n"));
  argv = {program, "--output=" + output, "--stand_ins=" + stand_ins, first,
          second};
  ASSERT_OK_AND_ASSIGN(run, RunProgram(program, argv, Capture::kOutput));
  EXPECT_EQ(run.wait_status, 0) << run.output;
  EXPECT_THAT(ReadFileToString(output),
              IsOkAndHolds("proved g\nno guarantee f\n"));

  std::string none = "/no/such/module";
  ASSERT_THAT(WriteStringToFile(
                  second, "@_ZN7bedrock10StandInForIEE6kNamesE = undef\n"),
              IsOk());
  for (const std::vector<std::string> &refused :
       {std::vector<std::string>{"--no_such=flag"},
        std::vector<std::string>{"--stand_ins=" + none},
        std::vector<std::string>{"--stand_ins=" + second},
        std::vector<std::string>{"--stand_ins=" + stand_ins, none},
        std::vector<std::string>{"--stand_ins=" + stand_ins,
                                 "--module=" + none},
        std::vector<std::string>{"--stand_ins=" + stand_ins,
                                 "--module=" + module, "--entry=none"}}) {
    argv = {program};
    argv.insert(argv.end(), refused.begin(), refused.end());
    ASSERT_OK_AND_ASSIGN(run, RunProgram(program, argv, Capture::kOutput));
    EXPECT_NE(run.wait_status, 0) << refused.front();
  }
}

}  // namespace
}  // namespace bedrock
