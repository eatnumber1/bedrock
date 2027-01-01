// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// MakeCruxModule with LLVM's own programs, on modules written here.
#include <sys/wait.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/proof/crux_module.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::HasSubstr;
using ::testing::Not;

// The module that MakeCruxModule makes of the bitcode of `text`. Its files are
// at `name` in the test's directory.
absl::StatusOr<std::string> Made(std::string_view name, std::string_view text,
                                 std::span<const Rewrite> rewrites = {}) {
  std::string path = absl::StrCat(testing::TempDir(), "/", name);
  std::string as = TestArgument("llvm_as");
  std::string input = absl::StrCat(path, ".bc");
  RETURN_IF_ERROR(WriteStringToFile(absl::StrCat(path, ".ll"), text));
  std::vector<std::string> argv = {as, absl::StrCat(path, ".ll"), "-o", input};
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(as, argv, Capture::kStdout));
  if (!WIFEXITED(run.wait_status) || WEXITSTATUS(run.wait_status) != 0) {
    return InvalidArgumentErrorBuilder() << "not a module: " << text;
  }
  std::string output = absl::StrCat(path, ".made.bc");
  RETURN_IF_ERROR(MakeCruxModule({.dis = TestArgument("llvm_dis"),
                                  .as = as,
                                  .rewrites = rewrites,
                                  .input = input,
                                  .output = output}));
  return ReadFileToString(output);
}

// A module with a source location at line `line`.
std::string LocationAt(int line) {
  return absl::StrCat(
      "%\"struct.std::__1::source_location::__impl\" = "
      "type { ptr, ptr, i32, i32 }\n"
      "@name = constant [2 x i8] c\"f\\00\"\n"
      "@where = constant %\"struct.std::__1::source_location::__impl\" "
      "{ ptr @name, ptr @name, i32 ",
      line, ", i32 7 }\n");
}

TEST(MakeCruxModuleTest, CodeThatMovedIsTheSameModule) {
  constexpr int kLine = 999;  // the next has one more digit
  absl::StatusOr<std::string> before = Made("moved", LocationAt(kLine));
  ASSERT_THAT(before, IsOk());
  // At the same path: a module holds the path of its bitcode.
  EXPECT_THAT(Made("moved", LocationAt(kLine + 1)), IsOkAndHolds(*before));
}

// A module in which clang or llvm-link gave a name the number `number`.
std::string NumberedName(int number) {
  std::string name = absl::StrCat("@f.", number);
  return absl::StrCat("define internal void ", name,
                      "() {\n  ret void\n}\n"
                      "@g = global ptr ",
                      name, "\n");
}

TEST(MakeCruxModuleTest, OtherNumbersOfNamesAreTheSameModule) {
  constexpr int kNumber = 9;  // the next has one more digit
  absl::StatusOr<std::string> before = Made("numbered", NumberedName(kNumber));
  ASSERT_THAT(before, IsOk());
  EXPECT_THAT(Made("numbered", NumberedName(kNumber + 1)),
              IsOkAndHolds(*before));
}

// A module that loads from a type in a function, which has the number `number`.
std::string TypeInAFunction(int number) {
  return absl::StrCat(
      "define i32 @f(ptr %p) {\n"
      "  %v = load i32, ptr %p, align 4, !tbaa !0\n"
      "  ret i32 %v\n}\n"
      "!0 = !{!1, !2, i64 0}\n!1 = !{!\"_ZTSN1a3$_",
      number,
      "E\", !2, i64 0}\n!2 = !{!\"int\", !3, i64 0}\n"
      "!3 = !{!\"Simple C++ TBAA\"}\n");
}

TEST(MakeCruxModuleTest, OtherNumbersOfTypesInFunctionsAreTheSameModule) {
  constexpr int kNumber = 9;  // the next has one more digit
  absl::StatusOr<std::string> before = Made("typed", TypeInAFunction(kNumber));
  ASSERT_THAT(before, IsOk());
  EXPECT_THAT(Made("typed", TypeInAFunction(kNumber + 1)),
              IsOkAndHolds(*before));
}

// A module with two types, each a struct in a template that takes a lambda:
// the first lambda at line 4 and the second at line `second`.
std::string TwoTypes(int second) {
  std::string type =
      absl::StrCat("%\"struct.Box<(lambda at a.cc:", second, ":36)>::In\"");
  return absl::StrCat(
      "%\"struct.Box<(lambda at a.cc:4:36)>::In\" = type { i32 }\n", type,
      " = type { i64 }\n"
      "@a = global %\"struct.Box<(lambda at a.cc:4:36)>::In\" "
      "zeroinitializer\n"
      "@b = global ",
      type, " zeroinitializer\n");
}

TEST(MakeCruxModuleTest, TwoTypesThatGetOneNameAreRefused) {
  EXPECT_THAT(Made("apart", TwoTypes(10)), IsOk());
  EXPECT_THAT(Made("clash", TwoTypes(5)),
              StatusIs(absl::StatusCode::kInternal, HasSubstr("llvm-as")));
}

// No proof: crux cannot run RE2, which finds the stand-in. Not tried again here
// (stand_ins_test.cc).
TEST(MakeCruxModuleTest, AStandInThatNothingUsesIsRefused) {
  constexpr std::string_view kModule =
      "@_ZN7bedrock10StandInForIXadL_Z1fiEEE6kNamesE = constant "
      "{ { [1 x ptr] }, ptr } "
      "{ { [1 x ptr] } { [1 x ptr] [ptr @_Z1fi] }, ptr @other }\n"
      "declare i32 @_Z1fi(i32)\n"
      "define i32 @other(i32 %0) {\n  ret i32 %0\n}\n";
  EXPECT_THAT(Made("unused", kModule),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("does not use: @_Z1fi")));
}

// No proof, none was tried: it is about what LLVM's own programs write. The
// rewrite is as of a function that takes any arguments, which crux can't read.
TEST(MakeCruxModuleTest, ARewriteMayNameAFunctionWithAStandIn) {
  constexpr std::string_view kModule =
      "@_ZN7bedrock10StandInForIXadL_Z1fiEEE6kNamesE = constant "
      "{ { [1 x ptr] }, ptr } "
      "{ { [1 x ptr] } { [1 x ptr] [ptr @_Z1fi] }, ptr @other }\n"
      "declare i32 @_Z1fi(i32)\n"
      "declare i32 @any(...)\n"
      "define i32 @other(i32 %0) {\n  ret i32 %0\n}\n"
      "define i32 @caller() {\n  %1 = call i32 (...) @any(i32 1)\n"
      "  ret i32 %1\n}\n";
  Rewrite rewrite = {.pattern = R"(call i32 \(\.\.\.\) @any\()",
                     .replacement = "call i32 @_Z1fi("};
  EXPECT_THAT(Made("rewritten", kModule, {&rewrite, 1}), IsOk());
}

// No proof, none tried: it is about what LLVM's own programs write.
TEST(TurnMistakeOnTest, TheModuleHasTheMistakeOn) {
  constexpr std::string_view kSwitch =
      "define i32 @PlantedInProof_(i32 %0) {\n"
      "  %2 = icmp eq i32 %0, 1234567890\n"
      "  %3 = zext i1 %2 to i32\n"
      "  ret i32 %3\n"
      "}\n";
  ASSERT_THAT(Made("planted", kSwitch), IsOk());
  std::string path = absl::StrCat(testing::TempDir(), "/planted");
  CruxModule module = {.dis = TestArgument("llvm_dis"),
                       .as = TestArgument("llvm_as"),
                       .input = absl::StrCat(path, ".made.bc"),
                       .output = absl::StrCat(path, ".on.bc")};
  constexpr int kMistake = 12;
  EXPECT_THAT(TurnMistakeOn(module, kMistake),
              IsOkAndHolds(HasSubstr("icmp eq i32 %0, 12\n")));
  module.input = module.output;
  EXPECT_THAT(TurnMistakeOn(module, 1),
              IsOkAndHolds(HasSubstr("icmp eq i32 %0, 12\n")));

  module.output = "/none/on.bc";
  EXPECT_THAT(TurnMistakeOn(module, kMistake), Not(IsOk()));
  module.input = "/none/off.bc";
  EXPECT_THAT(TurnMistakeOn(module, kMistake), Not(IsOk()));
  // One that writes nothing, and one that writes no bitcode.
  module.dis = "/bin/echo";
  module.as = "/bin/true";
  module.output = path;
  EXPECT_THAT(TurnMistakeOn(module, kMistake),
              StatusIs(absl::StatusCode::kNotFound));
  module.as = "/usr/bin/sort";
  EXPECT_THAT(TurnMistakeOn(module, kMistake),
              StatusIs(absl::StatusCode::kFailedPrecondition));
}

}  // namespace
}  // namespace bedrock
