// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/proof/by_value.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::HasSubstr;

TEST(ByValueTest, AFunctionUsesACopyOfItsArgument) {
  EXPECT_THAT(
      CopyByValueArguments(
          "%struct.S = type { i32, ptr }\n"
          "define void @f(ptr byval(%struct.S) align 8 captures(none) "
          "initializes((0, 8), (12, 16)) %0, i32 %1) #1 {\n"
          "  store i64 5, ptr %0, align 8, !dbg !7\n"
          "  %3 = call i32 @g(ptr %0, ptr %01, ptr %\"%0\", ptr @\"%0\")\n"
          "}\n"
          "define void @g(ptr %0) {\n"
          "  store i64 5, ptr %0, align 8\n"
          "}\n"
          "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1 immarg)\n"),
      IsOkAndHolds(
          "%struct.S = type { i32, ptr }\n"
          "define void @f(ptr byval(%struct.S) align 8 captures(none) "
          "initializes((0, 8), (12, 16)) %0, i32 %1) #1 {\n"
          "  %by_value.1 = alloca %struct.S, align 8\n"
          "  call void @llvm.memcpy.p0.p0.i64(ptr align 8 %by_value.1, "
          "ptr align 8 %0, i64 16, i1 false)\n"
          "  store i64 5, ptr %by_value.1, align 8, !dbg !7\n"
          "  %3 = call i32 @g(ptr %by_value.1, ptr %01, ptr %\"%0\", "
          "ptr @\"%0\")\n"
          "}\n"
          "define void @g(ptr %0) {\n"
          "  store i64 5, ptr %0, align 8\n"
          "}\n"
          "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1 immarg)\n"));
}

TEST(ByValueTest, TheCopiesAreMadeAfterTheFirstLabel) {
  EXPECT_THAT(
      CopyByValueArguments("define void @f(ptr byval([3 x i8]) %a, "
                           "ptr byval({ i8, i16 }) align 2 %\"b c\") {\n"
                           "entry:\n"
                           "  store ptr %a, ptr %\"b c\"\n"
                           "next:                    ; preds = %entry\n"
                           "  ret void\n"
                           "}\n"),
      IsOkAndHolds("define void @f(ptr byval([3 x i8]) %a, "
                   "ptr byval({ i8, i16 }) align 2 %\"b c\") {\n"
                   "entry:\n"
                   "  %by_value.1 = alloca [3 x i8], align 1\n"
                   "  call void @llvm.memcpy.p0.p0.i64(ptr align 1 "
                   "%by_value.1, ptr align 1 %a, i64 3, i1 false)\n"
                   "  %by_value.2 = alloca { i8, i16 }, align 2\n"
                   "  call void @llvm.memcpy.p0.p0.i64(ptr align 2 "
                   "%by_value.2, ptr align 2 %\"b c\", i64 4, i1 false)\n"
                   "  store ptr %by_value.1, ptr %by_value.2\n"
                   "next:                    ; preds = %entry\n"
                   "  ret void\n"
                   "}\n"
                   "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"));
}

struct Sized {
  std::string_view type;
  std::string_view size;
};

TEST(ByValueTest, ACopyIsAsLongAsItsType) {
  for (const Sized &sized : {
           Sized{.type = "{ i8, i64, i8 }", .size = "24"},
           Sized{.type = "<{ i8, i64, i8 }>", .size = "10"},
           Sized{.type = "{ i8, <{ i32, i8 }>, i16 }", .size = "8"},
           Sized{.type = "{ [3 x { i32, i8 }], i1 }", .size = "28"},
           Sized{.type = "{ float, double, ptr }", .size = "24"},
           Sized{.type = "{ x86_fp80, i8 }", .size = "32"},
           Sized{.type = "{ i128, i8 }", .size = "32"},
           Sized{.type = "%\"a, b\"", .size = "12"},
           Sized{.type = "{}", .size = "0"},
       }) {
    EXPECT_THAT(CopyByValueArguments(absl::StrCat(
                    "%\"a, b\" = type { %c, i8 }\n%c = type { i32, i32 }\n"
                    "define void @f(ptr byval(",
                    sized.type, ") align 8 %0) {\n  ret void\n}\n")),
                IsOkAndHolds(HasSubstr(
                    absl::StrCat("%0, i64 ", sized.size, ", i1 false)"))))
        << sized.type;
  }
}

TEST(ByValueTest, WhatIsNotUnderstoodIsRefused) {
  for (std::string_view arguments : {
           "ptr byval({ <4 x i32> }) align 16 %0",
           "ptr byval([3 x i8) align 8 %0",
           "ptr byval([n x i8]) align 8 %0",
           "ptr byval(%unknown) align 8 %0",
           "ptr byval(%hidden) align 8 %0",
           "ptr byval(%0) align 8 %0",
           "ptr byval(i64) align 8",
       }) {
    EXPECT_THAT(CopyByValueArguments(
                    absl::StrCat("%0 = type { i32 }\n%hidden = type opaque\n"
                                 "define void @f(",
                                 arguments, ") {\n  ret void\n}\n")),
                StatusIs(absl::StatusCode::kInternal))
        << arguments;
  }
}

}  // namespace
}  // namespace bedrock
