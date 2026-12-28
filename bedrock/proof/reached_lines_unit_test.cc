// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// No proof, and none tried: these functions are of texts that regular
// expressions read, and crux-llvm has no stand-in for RE2.
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/proof/reached_lines.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::Not;

// The debug information of a function f in src/a.cc, line 3, in which line 5
// was inlined at line 4; and of a line of another file.
constexpr std::string_view kPlaces =
    "!llvm.dbg.cu = !{!0}\n"
    "!llvm.module.flags = !{!8}\n"
    "!0 = distinct !DICompileUnit(language: DW_LANG_C_plus_plus_20, file: !1)\n"
    "!1 = !DIFile(filename: \"src/a.cc\", directory: \"/d\")\n"
    "!2 = distinct !DISubprogram(name: \"f\", scope: !1, file: !1, line: 3)\n"
    "!3 = distinct !DISubprogram(name: \"g\", scope: !1, file: !1, line: 5)\n"
    "!4 = !DILocation(line: 4, column: 1, scope: !2)\n"
    "!5 = !DILocation(line: 5, column: 1, scope: !7, inlinedAt: !4)\n"
    "!6 = !DILocation(line: 6, column: 1, scope: !2)\n"
    "!7 = distinct !DILexicalBlock(scope: !3, line: 5, column: 1)\n"
    "!8 = !{i32 7, !\"PIC Level\", i32 2}\n"
    "!9 = distinct !{!9, !4, !6, !10}\n"
    "!10 = !{!\"llvm.loop.mustprogress\"}\n"
    "!11 = !DIFile(filename: \"other/b.h\", directory: \"/d\")\n"
    "!12 = distinct !DISubprogram(name: \"h\", scope: !11, file: !11)\n"
    "!13 = !DILocation(line: 7, column: 1, scope: !12)\n"
    "!14 = !DILocation(line: 0, scope: !2)";

// A module with this function and the one that the proof runs.
std::string Module(std::string_view body) {
  return absl::StrCat("define void @f(i32 %0) !dbg !2 {\n", body,
                      "}\n"
                      "define i32 @main() {\n"
                      "  ret i32 0\n"
                      "}\n",
                      kPlaces);
}

// The text up to the end of the first function.
std::string FunctionOf(const ProbedModule &module) {
  return module.text.substr(0, module.text.find("\n}\n"));
}

TEST(ProbeLinesTest, TheFirstInstructionOfALineSetsItsFlag) {
  ASSERT_OK_AND_ASSIGN(
      ProbedModule made,
      ProbeLines(Module("  %2 = add i32 %0, 1, !dbg !4\n"
                        "  %3 = add i32 %2, 1, !dbg !4\n"
                        "  call void @g(), !dbg !6, !heapallocsite !2\n"
                        "  ret void, !dbg !6\n"),
                 "src/", {{"main"}}));
  EXPECT_THAT(made.lines, ElementsAre("src/a.cc:4", "src/a.cc:6"));
  EXPECT_EQ(FunctionOf(made),
            "define void @f(i32 %0) {\n"
            "  store i8 1, ptr @proof_ran_0.flag\n"
            "  %2 = add i32 %0, 1\n"
            "  %3 = add i32 %2, 1\n"
            "  store i8 1, ptr @proof_ran_1.flag\n"
            "  call void @g()\n"
            "  ret void");
  EXPECT_THAT(made.text, HasSubstr("@proof_ran_1 = private constant [12 x i8] "
                                   "c\"proof-ran-1\\00\"\n"));
  EXPECT_THAT(made.text,
              HasSubstr("@proof_ran_1.flag = internal global i8 0\n"));
}

TEST(ProbeLinesTest, TheEntryChecksTheFlagsWhereItReturns) {
  ASSERT_OK_AND_ASSIGN(ProbedModule made,
                       ProbeLines("define i32 @main() {\n"
                                  "  %1 = add i32 1, 1, !dbg !4\n"
                                  "  ret i32 %1\n"
                                  "}\n" +
                                      std::string(kPlaces),
                                  "src/", {{"main"}}));
  EXPECT_THAT(
      FunctionOf(made),
      AllOf(HasSubstr("  %1 = add i32 1, 1\n"
                      "  %proof_ran.3.0 = load i8, ptr @proof_ran_0.flag\n"),
            HasSubstr("  call void @crucible_assert(i8 zeroext "
                      "%proof_ran.3.0.checked, ptr @proof_ran_0, i32 0)\n"
                      "  ret i32 %1")));
}

// The place of a function that does not come back.
TEST(ProbeLinesTest, SoDoesEachOtherEndOfARun) {
  ASSERT_OK_AND_ASSIGN(
      ProbedModule made,
      ProbeLines(Module("  ret void, !dbg !4\n"), "src/", {{"f", "main"}}));
  EXPECT_THAT(FunctionOf(made), HasSubstr("call void @crucible_assert("));
  EXPECT_THAT(made.text.substr(FunctionOf(made).size()),
              HasSubstr("call void @crucible_assert("));
}

TEST(ProbeLinesTest, AnEndThatDoesNotReturnIsAnError) {
  EXPECT_THAT(
      ProbeLines(Module("  ret void, !dbg !4\n"), "src/", {{"main", "mai"}}),
      StatusIs(absl::StatusCode::kInvalidArgument,
               HasSubstr("@mai() returns")));
}

TEST(ProbeLinesTest, NoPlaceIsLeft) {
  ASSERT_OK_AND_ASSIGN(
      ProbedModule made,
      ProbeLines(Module("  ret void, !dbg !4\n"), "src/", {{"main"}}));
  EXPECT_THAT(made.text, Not(HasSubstr("!DI")));
  EXPECT_THAT(made.text, Not(HasSubstr("dbg")));
  EXPECT_THAT(made.text, HasSubstr("\n!9 = distinct !{!9, !10}\n"));
  EXPECT_THAT(made.text, HasSubstr("\n!8 = !{i32 7, !\"PIC Level\", i32 2}\n"));
}

TEST(ProbeLinesTest, ALineThatWasInlinedIsRunWithTheCallOfIt) {
  EXPECT_THAT(
      ProbeLines(Module("  ret void, !dbg !5\n"), "src/", {{"main"}}),
      IsOkAndHolds(testing::Field(&ProbedModule::lines,
                                  ElementsAre("src/a.cc:5", "src/a.cc:4"))));
}

TEST(ProbeLinesTest, OtherFilesAndPlacesWithoutALineHaveNone) {
  EXPECT_THAT(
      ProbeLines(Module("  %2 = add i32 %0, 1, !dbg !13\n"
                        "  %3 = add i32 %0, 2, !dbg !14\n"
                        "  ret void\n"),
                 "src/", {{"main"}}),
      IsOkAndHolds(testing::Field(&ProbedModule::lines, testing::IsEmpty())));
}

// Of a location, a scope or a file that the module does not have, and of a
// location without a scope.
TEST(ProbeLinesTest, APlaceThatNamesNoFileHasNoLine) {
  std::string module = Module(
      "  %2 = add i32 %0, 1, !dbg !96\n"
      "  %3 = add i32 %0, 2, !dbg !20\n"
      "  %4 = add i32 %0, 3, !dbg !21\n"
      "  %5 = add i32 %0, 4, !dbg !23\n"
      "  ret void\n");
  absl::StrAppend(&module,
                  "\n!20 = !DILocation(line: 8, scope: !97)"
                  "\n!21 = !DILocation(line: 8, scope: !22)"
                  "\n!22 = distinct !DISubprogram(name: \"i\", file: !98)"
                  "\n!23 = !DILocation(line: 8)");
  EXPECT_THAT(
      ProbeLines(module, "", {{"main"}}),
      IsOkAndHolds(testing::Field(&ProbedModule::lines, testing::IsEmpty())));
}

TEST(ProbeLinesTest, EachBlockSetsItsOwn) {
  ASSERT_OK_AND_ASSIGN(ProbedModule made,
                       ProbeLines(Module("  br label %2, !dbg !4\n"
                                         "\n"
                                         "2:\n"
                                         "  ret void, !dbg !4\n"),
                                  "src/", {{"main"}}));
  EXPECT_THAT(made.lines, ElementsAre("src/a.cc:4"));
  EXPECT_THAT(FunctionOf(made),
              HasSubstr("2:\n"
                        "  store i8 1, ptr @proof_ran_0.flag\n"));
}

// LLVM takes nothing between those that begin a block, in the text of one
// instruction, or between a last call and its return.
TEST(ProbeLinesTest, AFlagIsSetWhereLlvmTakesAStore) {
  ASSERT_OK_AND_ASSIGN(ProbedModule made,
                       ProbeLines(Module("  %2 = phi i32 [ 1, %0 ], !dbg !4\n"
                                         "  %3 = phi i32 [ 1, %0 ], !dbg !4\n"
                                         "  switch i32 %0, label %4 [\n"
                                         "    i32 1, label %4\n"
                                         "  ], !dbg !4\n"
                                         "\n"
                                         "4:\n"
                                         "  musttail call void @g()\n"
                                         "  ret void, !dbg !6\n"
                                         "\n"
                                         "5:\n"
                                         "  %6 = landingpad i32\n"
                                         "          cleanup, !dbg !4\n"
                                         "  resume i32 %6, !dbg !4\n"),
                                  "src/", {{"main"}}));
  EXPECT_EQ(FunctionOf(made),
            "define void @f(i32 %0) {\n"
            "  %2 = phi i32 [ 1, %0 ]\n"
            "  %3 = phi i32 [ 1, %0 ]\n"
            "  store i8 1, ptr @proof_ran_0.flag\n"
            "  switch i32 %0, label %4 [\n"
            "    i32 1, label %4\n"
            "  ]\n"
            "\n"
            "4:\n"
            "  musttail call void @g()\n"
            "  ret void\n"
            "\n"
            "5:\n"
            "  %6 = landingpad i32\n"
            "          cleanup\n"
            "  store i8 1, ptr @proof_ran_0.flag\n"
            "  resume i32 %6");
}

TEST(ProbeLinesTest, TheProofsOwnChecksGo) {
  ASSERT_OK_AND_ASSIGN(
      ProbedModule made,
      ProbeLines(absl::StrCat("declare void @crucible_assert(i8, ptr, i32)\n",
                              Module("  tail call void @crucible_assert("
                                     "i8 0, ptr null, i32 1), !dbg !4\n"
                                     "  ret void\n")),
                 "src/", {{"main"}}));
  EXPECT_THAT(made.text, Not(HasSubstr("call void @crucible_assert(i8 0")));
  EXPECT_THAT(made.text, Not(HasSubstr("ptr null, i32 1)")));
  EXPECT_THAT(made.text, HasSubstr("declare signext i8 @crucible_int8_t(ptr)"));
  EXPECT_THAT(made.text, Not(HasSubstr("declare void @crucible_assert(i8 z")));
}

TEST(ProbeLinesTest, WhatTheProofDeclaresIsNotDeclaredAgain) {
  ASSERT_OK_AND_ASSIGN(
      ProbedModule made,
      ProbeLines(absl::StrCat("declare i8 @crucible_int8_t(ptr)\n",
                              Module("  ret void, !dbg !4\n")),
                 "src/", {{"main"}}));
  EXPECT_THAT(made.text, Not(HasSubstr("declare signext i8")));
}

TEST(ProbeLinesTest, AModuleWithoutPlacesIsAnError) {
  EXPECT_THAT(
      ProbeLines("define void @f() {\n  ret void\n}\n", "src/", {{"main"}}),
      StatusIs(absl::StatusCode::kInvalidArgument,
               HasSubstr("-gline-tables-only")));
}

TEST(ReachedLinesTest, ALineIsReachedIfItsCheckIsDisproved) {
  EXPECT_THAT(ReachedLines("[Crux] Found counterexample for verification goal\n"
                           "[Crux]   proof-ran-2:0:0: error: in main\n"
                           "[Crux] Found counterexample for verification goal\n"
                           "[Crux]   proof-ran-0:0:0: error: in main\n"
                           "[Crux] Overall status: Invalid.\n"
                           "exit 1\n",
                           {"src/a.cc:10", "src/a.cc:7", "src/a.cc:9"}),
              IsOkAndHolds("missed src/a.cc:7\n"
                           "reached src/a.cc:9\n"
                           "reached src/a.cc:10\n"));
}

TEST(ReachedLinesTest, ACheckThatIsNotDecidedReachesNoLine) {
  EXPECT_THAT(ReachedLines("[Crux] Failed to prove verification goal\n"
                           "[Crux]   proof-ran-0:0:0: error: in main\n"
                           "[Crux] Found counterexample for verification goal\n"
                           "[Crux]   proof-ran-1:0:0: error: in main\n"
                           "[Crux] Overall status: Invalid.\n",
                           {"src/a.cc:1", "src/a.cc:2"}),
              IsOkAndHolds("missed src/a.cc:1\nreached src/a.cc:2\n"));
}

TEST(ReachedLinesTest, ARunThatDidNotEndSaysNothing) {
  EXPECT_THAT(ReachedLines("[Crux]   proof-ran-0:0:0: error: in main\n"
                           "exit 137\n",
                           {"src/a.cc:1"}),
              StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("137")));
}

TEST(ReachedLinesTest, OtherLinesThanTheModulesAreAnError) {
  EXPECT_THAT(ReachedLines("[Crux] Found counterexample for verification goal\n"
                           "[Crux]   proof-ran-1:0:0: error: in main\n"
                           "[Crux] Overall status: Invalid.\n",
                           {"src/a.cc:1"}),
              StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("1")));
  EXPECT_THAT(
      ReachedLines("[Crux] Overall status: Valid.\n", {"src/a.cc"}),
      StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("FILE:LINE")));
}

TEST(ReachedByAnyTest, NamesALineOnceThatOneReaches) {
  EXPECT_EQ(ReachedByAny({"missed a.cc:1\nreached a.cc:2\n",
                          "reached a.cc:1\nreached a.cc:2\nmissed b.cc:1\n"}),
            "reached a.cc:1\nreached a.cc:2\n");
  EXPECT_EQ(ReachedByAny({}), "");
}

}  // namespace
}  // namespace bedrock
