// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof: crux cannot run RE2, which reads the module, as dcfs's proofs of
// its parsers have shown, nor start a program. Not tried again for this.
#include "bedrock/proof/promise_list.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/environment.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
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

TEST(PromiseListTest, SaysOfEachWhetherItIsProved) {
  EXPECT_EQ(PromiseList({"f", "g", "h"}, {"g", "in_line"}),
            "proved g\n"
            "proved in_line\n"
            "no promise f\n"
            "no promise h\n");
}

TEST(PromiseListTest, TheProgramListsAllFilesOfALibraryOrSaysWhyNot) {
  ASSERT_OK_AND_ASSIGN(auto environment, ReadEnvironment());
  std::string program = environment["PROMISE_LIST"];
  std::string first = absl::StrCat(testing::TempDir(), "/first.ll");
  std::string second = absl::StrCat(testing::TempDir(), "/second.ll");
  std::string stand_ins = absl::StrCat(testing::TempDir(), "/stand_ins.ll");
  std::string output = absl::StrCat(testing::TempDir(), "/list.txt");
  ASSERT_THAT(WriteStringToFile(first, "define i32 @f(i32 %0) {"), IsOk());
  ASSERT_THAT(WriteStringToFile(second, "define i32 @g(i32 %0) {"), IsOk());
  ASSERT_THAT(WriteStringToFile(
                  stand_ins,
                  "@_ZN7bedrock10StandInForIXadL_Z1gEEE6kNamesE = constant %n "
                  "{ ptr @g, ptr @other }, align 8\n"),
              IsOk());
  std::vector<std::string> argv = {program, "--output=" + output,
                                   "--stand_ins=" + stand_ins, first, second};
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunProgram(program, argv, Capture::kOutput));
  EXPECT_EQ(run.wait_status, 0) << run.output;
  EXPECT_THAT(ReadFileToString(output),
              IsOkAndHolds("proved g\nno promise f\n"));

  std::string none = "/no/such/module";
  ASSERT_THAT(WriteStringToFile(
                  second, "@_ZN7bedrock10StandInForIEE6kNamesE = undef\n"),
              IsOk());
  for (const std::vector<std::string> &refused :
       {std::vector<std::string>{"--no_such=flag"},
        std::vector<std::string>{"--stand_ins=" + none},
        std::vector<std::string>{"--stand_ins=" + second},
        std::vector<std::string>{"--stand_ins=" + stand_ins, none}}) {
    argv = {program};
    argv.insert(argv.end(), refused.begin(), refused.end());
    ASSERT_OK_AND_ASSIGN(run, RunProgram(program, argv, Capture::kOutput));
    EXPECT_NE(run.wait_status, 0) << refused.front();
  }
}

}  // namespace
}  // namespace bedrock
