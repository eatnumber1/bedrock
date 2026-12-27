// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/crux_module.h"

#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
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
