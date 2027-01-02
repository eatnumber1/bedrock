// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/crux_module.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::Field;
using ::testing::HasSubstr;

TEST(ParseRewriteTest, TakesAPatternAndAReplacement) {
  EXPECT_THAT(ParseRewrite(R"(call (@a)\(=>try \1()"),
              IsOkAndHolds(AllOf(Field(&Rewrite::pattern, R"(call (@a)\()"),
                                 Field(&Rewrite::replacement, R"(try \1()"))));
}

TEST(ParseRewriteTest, RefusesWhatIsNone) {
  for (std::string_view argument :
       {"call @a", "=>call @b", "call @a(=>call @b", R"(call @a=>\1)"}) {
    EXPECT_THAT(ParseRewrite(argument),
                StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("@")))
        << argument;
  }
}

TEST(RewriteForCruxTest, MakesTheProofsOwnRewritesInTurn) {
  std::vector<Rewrite> rewrites = {
      {.pattern = R"(call i32 \(i32, \.\.\.\) @(prctl)\()",
       .replacement = R"(call i32 @first_\1()"},
      {.pattern = "@first_", .replacement = "@proof_"}};
  EXPECT_EQ(RewriteForCrux("  %1 = tail call i32 (i32, ...) @prctl(i32 1)\n"
                           "  %2 = call i32 @other(i32 1)\n",
                           rewrites),
            "  %1 = tail call i32 @proof_prctl(i32 1)\n"
            "  %2 = call i32 @other(i32 1)\n");
}

TEST(RewriteForCruxTest, AStructStartsAsUndef) {
  EXPECT_EQ(RewriteForCrux("  %1 = insertvalue { i8, i64 } poison, i8 %0, 0\n"
                           "  %2 = insertvalue { i8, i64 } "
                           "{ i8 1, i64 poison }, i64 %0, 1\n",
                           {}),
            "  %1 = insertvalue { i8, i64 } undef, i8 %0, 0\n"
            "  %2 = insertvalue { i8, i64 } { i8 1, i64 undef }, i64 %0, 1\n");
}

TEST(RewriteForCruxTest, EachPoisonOfAVectorOrACallIsUndef) {
  EXPECT_EQ(RewriteForCrux("  %1 = shufflevector <2 x i64> %0, <2 x i64> "
                           "poison, <2 x i32> <i32 0, i32 poison>\n"
                           "  call void @f(i64 poison, i64 poison)\n",
                           {}),
            "  %1 = shufflevector <2 x i64> %0, <2 x i64> "
            "undef, <2 x i32> <i32 0, i32 undef>\n"
            "  call void @f(i64 undef, i64 undef)\n");
}

TEST(RewriteForCruxTest, OtherPoisonStays) {
  EXPECT_EQ(RewriteForCrux("  %1 = phi i64 [ poison, %2 ]\n", {}),
            "  %1 = phi i64 [ poison, %2 ]\n");
}

// No proof: crux cannot run RE2, which makes the rewrites; not tried again for
// this.
TEST(RewriteForCruxTest, ACallGivenPoisonThatMayNotBeIsAFailedCheck) {
  constexpr std::string_view kCheck =
      "  call void @crucible_assert(i8 zeroext 0, ptr "
      "@proof_undefined_argument, i32 0)\n";
  constexpr std::string_view kDeclaration =
      "declare void @crucible_assert(i8 zeroext, ptr, i32)\n";
  constexpr std::string_view kText =
      "\n@proof_undefined_argument = private constant [22 x i8] "
      "c\"an undefined argument\\00\"\n";
  for (std::string_view call :
       {"  %1 = call i32 @f(i32 noundef POISON)\n",
        "  call void @f(i32 1, ptr noundef nonnull align 8 POISON)\n",
        "  tail call void @llvm.assume(i1 POISON)\n",
        "  call void @f(<2 x i32> noundef <i32 1, i32 POISON>)\n",
        "  call i8 @\"f(\"(ptr noundef initializes((0, 4)) POISON, i8 2)\n"}) {
    std::string given = absl::StrReplaceAll(call, {{"POISON", "poison"}});
    std::string made = absl::StrReplaceAll(call, {{"POISON", "undef"}});
    EXPECT_EQ(RewriteForCrux(given, {}),
              absl::StrCat(kCheck, made, "\n", kDeclaration, kText));
    // It is declared once.
    EXPECT_EQ(RewriteForCrux(absl::StrCat(kDeclaration, given), {}),
              absl::StrCat(kDeclaration, kCheck, made, kText));
  }
  // Where it may be, and in a line that ends before the call does.
  for (std::string_view call : {"  %1 = call noundef i32 @f(i32 POISON)\n",
                                "  call void @f(i32 noundef 1, i32 POISON)\n",
                                "  call void @f(i32 POISON\n"}) {
    EXPECT_EQ(
        RewriteForCrux(absl::StrReplaceAll(call, {{"POISON", "poison"}}), {}),
        absl::StrReplaceAll(call, {{"POISON", "undef"}}));
  }
}

TEST(RewriteForCruxTest, AnEmptyAsmIsItsOperand) {
  EXPECT_EQ(RewriteForCrux("  %2 = tail call noundef i64 asm \"\", "
                           "\"=r,0,~{dirflag}\"(i64 %1) #3, !srcloc !4\n",
                           {}),
            "  %2 = or i64 %1, 0\n");
}

TEST(RewriteForCruxTest, AnAlignBundleIsDropped) {
  EXPECT_EQ(RewriteForCrux("  call void @llvm.assume(i1 true) "
                           "[ \"align\"(ptr %1, i64 8) ]\n",
                           {}),
            "  call void @llvm.assume(i1 true)\n");
}

// No proof tried: the matching is RE2's, which crux can't run.
TEST(RewriteForCruxTest, AThreadsVariableIsTheOnlyThreads) {
  EXPECT_EQ(RewriteForCrux("  %1 = tail call align 8 ptr "
                           "@llvm.threadlocal.address.p0(ptr align 8 @a.b)\n"
                           "  %2 = call noundef nonnull align 4 ptr "
                           "@llvm.threadlocal.address.p0(ptr nonnull @c), "
                           "!dbg !7\n",
                           {}),
            "  %1 = getelementptr i8, ptr @a.b, i64 0\n"
            "  %2 = getelementptr i8, ptr @c, i64 0, !dbg !7\n");
}

TEST(RewriteForCruxTest, ACopyOfAnUnknownLengthIsTheStubs) {
  EXPECT_EQ(RewriteForCrux(
                "  call void @llvm.memcpy.p0.p0.i64(ptr align 8 %a, "
                "ptr nonnull align 8 %b, i64 %n, i1 false)\n"
                "  call void @llvm.memmove.p0.p0.i64(ptr %a, ptr null, "
                "i64 %n, i1 false)\n"
                "  call void @llvm.memcpy.p0.p0.i64(ptr %a, ptr %b, i64 16, "
                "i1 false)\n",
                {}),
            "  call void @proof_memcpy_n(ptr %a, ptr %b, i64 %n)\n"
            "  call void @proof_memmove_n(ptr %a, ptr null, i64 %n)\n"
            "  call void @llvm.memcpy.p0.p0.i64(ptr %a, ptr %b, i64 16, "
            "i1 false)\n");
}

// Each form is what clang writes for one of dcfs's proofs, shortened.
TEST(ForgetLinesTest, EachSourceLocationIsTheSame) {
  EXPECT_EQ(
      ForgetLines("@.constant.5 = private unnamed_addr constant "
                  "%\"struct.std::__1::source_location::__impl\" { ptr "
                  "@.str.8, ptr @.str.5.9, i32 5153, i32 47 }, align 8\n"),
      "@.constant.5 = private unnamed_addr constant "
      "%\"struct.std::__1::source_location::__impl\" { ptr "
      "@.str.8, ptr @.str.5.9, i32 1111, i32 11 }, align 8\n");
}

TEST(ForgetLinesTest, EachLogMessageIsOfTheSameLine) {
  EXPECT_EQ(ForgetLines(
                "  call void @_ZN4absl12lts_2026081712log_internal10LogMessage"
                "C1EPKciNS2_10WarningTagE(ptr noundef nonnull align 8 "
                "dereferenceable(16) %15, ptr noundef nonnull @.str.8, i32 "
                "noundef 5165) #71, !noalias !3220\n"
                "  call void @_ZN4absl12lts_2026081712log_internal15"
                "LogMessageFatalC1EPKciNS0_11string_viewE(ptr %1, ptr @.str, "
                "i32 noundef 12, ptr %2, i64 34)\n"),
            "  call void @_ZN4absl12lts_2026081712log_internal10LogMessage"
            "C1EPKciNS2_10WarningTagE(ptr noundef nonnull align 8 "
            "dereferenceable(16) %15, ptr noundef nonnull @.str.8, i32 "
            "noundef 1111) #71, !noalias !3220\n"
            "  call void @_ZN4absl12lts_2026081712log_internal15"
            "LogMessageFatalC1EPKciNS0_11string_viewE(ptr %1, ptr @.str, "
            "i32 noundef 1111, ptr %2, i64 34)\n");
}

// The name of a function that takes a lambda says where the lambda is. It keeps
// its length, which is in the array's type.
TEST(ForgetLinesTest, EachLambdaInANameHasOnlyOnesForDigits) {
  EXPECT_EQ(ForgetLines("@.str.1 = private unnamed_addr constant [71 x i8] "
                        "c\"F() [Op = (lambda at dcfs/b2.cc:2540:7), Other = "
                        "(lambda at dcfs/b2.cc:98:43)]\\00\", align 1\n"),
            "@.str.1 = private unnamed_addr constant [71 x i8] "
            "c\"F() [Op = (lambda at dcfs/b2.cc:1111:1), Other = "
            "(lambda at dcfs/b2.cc:11:11)]\\00\", align 1\n");
}

// Without a user llvm-as leaves the node out, which has the assembler's place.
// No proof, and none tried: RE2 matches here, which crux-llvm can't run.
TEST(ForgetLinesTest, NoAssemblerSaysWhereItWas) {
  EXPECT_EQ(ForgetLines("  %2 = call i64 asm \"rdtsc\", \"=r\"() #3, "
                        "!srcloc !4\n"
                        "  call void asm \"\", \"\"(), !srcloc !12, "
                        "!noalias !3\n"),
            "  %2 = call i64 asm \"rdtsc\", \"=r\"() #3\n"
            "  call void asm \"\", \"\"(), !noalias !3\n");
}

// The name of a source that the build made. The digits are of the build's
// settings, and change with ones that the source does not see.
// No proof, and none tried: RE2 matches here, which crux-llvm can't run.
TEST(ForgetLinesTest, TheSettingsInAPathAreOnlyOnes) {
  EXPECT_EQ(ForgetLines("@.str.1 = private unnamed_addr constant [44 x i8] "
                        "c\"bazel-out/k8-fastbuild-ST-21ad077808d2/bin/a.cc\\00"
                        "\", align 1\n"),
            "@.str.1 = private unnamed_addr constant [44 x i8] "
            "c\"bazel-out/k8-fastbuild-ST-111111111111/bin/a.cc\\00"
            "\", align 1\n");
}

TEST(ForgetAccessTypesTest, OnlyTheTypesGo) {
  EXPECT_EQ(ForgetAccessTypes(
                "  %2 = load i64, ptr %1, align 8, !tbaa !41, !noundef !5\n"
                "  store i32 0, ptr %1, align 4, !tbaa !7\n"
                "  call void @f(ptr %1), !tbaa.struct !12, !noalias !3\n"),
            "  %2 = load i64, ptr %1, align 8, !noundef !5\n"
            "  store i32 0, ptr %1, align 4\n"
            "  call void @f(ptr %1), !noalias !3\n");
}

TEST(ForgetLinesTest, OtherNumbersStay) {
  constexpr std::string_view kOther =
      "@a = constant %struct.of_numbers { ptr @b, ptr @c, i32 5, i32 6 }\n"
      "@d = constant [12 x i8] c\"at a.cc:12:3\"\n"
      "  call void @f(ptr %1, ptr @.str, i32 noundef 12)\n"
      "  call void @_ZN4absl12log_internal10LogMessageC1EPKciNS2_7InfoTagE("
      "ptr %1, ptr @.str, i32 noundef %2)\n";
  EXPECT_EQ(ForgetLines(kOther), kOther);
}

TEST(RewriteFromLlvm23Test, AnAddressIsAnInteger) {
  EXPECT_EQ(RewriteFromLlvm23("  %1 = ptrtoaddr ptr %0 to i64\n"),
            "  %1 = ptrtoint ptr %0 to i64\n");
}

TEST(RewriteFromLlvm23Test, AnExchangeOfAPointerIsOfItsBits) {
  EXPECT_EQ(
      RewriteFromLlvm23(
          "  %1 = atomicrmw xchg ptr @p, ptr %0 acq_rel, align 8, !tbaa !3\n"),
      "  %proof_in.1 = ptrtoint ptr %0 to i64\n"
      "  %proof_out.1 = atomicrmw xchg ptr @p, i64 %proof_in.1 acq_rel, "
      "align 8\n"
      "  %1 = inttoptr i64 %proof_out.1 to ptr\n");
}

TEST(RewriteFromLlvm23Test, ANonNullBundleIsDropped) {
  EXPECT_EQ(RewriteFromLlvm23("  call void @llvm.assume(i1 true) "
                              "[ \"nonnull\"(ptr %1) ]\n"),
            "  call void @llvm.assume(i1 true)\n");
}

TEST(RewriteFromLlvm23Test, TheModulesAsmIsOfNoProcessor) {
  EXPECT_EQ(RewriteFromLlvm23("module asm(target_cpu: \"x86-64\", "
                              "target_features: \"+cx8\")\n  \".globl x\"\n"),
            "module asm\n  \".globl x\"\n");
}

}  // namespace
}  // namespace bedrock
