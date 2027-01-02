// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which addresses the pass calculates again. That it changes nothing else is
// proved of each run (address_check.h).
//
// No proof, and none tried: what is said here is where an address is best, and
// not what a program does.
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "re2/re2.h"
#include "tools/sink_addresses/testonly/optimize.h"

namespace bedrock {
namespace {

using ::testing::Contains;
using ::testing::HasSubstr;

// The lines of `change` but for those that begin with `not_these`, without the
// mark at their start.
std::string Side(std::string_view change, char not_these) {
  std::vector<std::string_view> lines;
  for (std::string_view line :
       absl::StrSplit(change, '\n', absl::SkipEmpty())) {
    if (line.front() != not_these) lines.push_back(line.substr(1));
  }
  return absl::StrJoin(lines, "\n");
}

// Without what LLVM finds out besides.
std::string Plain(std::string text) {
  RE2::GlobalReplace(&text, R"( +;.*)", "");
  RE2::GlobalReplace(&text, R"(tail call)", "call");
  RE2::GlobalReplace(&text, R"( nonnull)", "");
  RE2::GlobalReplace(&text, R"( #\d+)", "");
  RE2::GlobalReplace(&text, R"(, align \d+)", "");
  RE2::GlobalReplace(&text, R"(\n\n)", "\n");
  return text;
}

// A function of %p, %yes, %way and %n that returns nothing. Of its lines, the
// pass takes away those with a - and adds those with a +.
class SinkAddressesTest
    : public testing::TestWithParam<NamedInput<std::string_view>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(SinkAddressesTest, CalculatesAgain) {
  ASSERT_OK_AND_ASSIGN(
      Optimized optimized,
      Optimize(
          absl::StrCat("declare void @use(ptr)\n"
                       "declare i1 @call()\n"
                       "define void @f(ptr %p, i1 %yes, i32 %way, i64 %n) {\n",
                       Side(GetParam().input, '+'), "\n}\n")));
  ASSERT_EQ(optimized.wait_status, 0) << optimized.errors;
  EXPECT_THAT(Plain(optimized.text),
              HasSubstr(absl::StrCat(Side(GetParam().input, '-'), "\n}\n")));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, SinkAddressesTest,
    testing::ValuesIn(std::vector<NamedInput<std::string_view>>{
        // An argument, and what is stored.
        {"AfterACall", R"(
 entry:
   %a = getelementptr i8, ptr %p, i64 8
   call void @use(ptr %a)
-  call void @use(ptr %a)
-  store ptr %a, ptr %p
+  %0 = getelementptr i8, ptr %p, i64 8
+  call void @use(ptr %0)
+  %1 = getelementptr i8, ptr %p, i64 8
+  store ptr %1, ptr %p
   ret void)"},
        {"NotWithoutACall", R"(
 entry:
   %a = getelementptr i8, ptr %p, i64 8
   store ptr %a, ptr %p
   call void @use(ptr %a)
   ret void)"},
        {"NotToReadOrWriteThere", R"(
 entry:
   %a = getelementptr i8, ptr %p, i64 8
   call void @use(ptr %p)
   %b = load ptr, ptr %a
   call void @use(ptr %b)
   store ptr %b, ptr %a
   ret void)"},
        // The other way does without it then.
        {"OnAWayOfItsOwn", R"(
 entry:
   %a = getelementptr i8, ptr %p, i64 8
   store ptr %a, ptr %p
   br i1 %yes, label %one, label %two
 one:
-  call void @use(ptr %a)
+  %0 = getelementptr i8, ptr %p, i64 8
+  call void @use(ptr %0)
   br label %two
 two:
   ret void)"},
        {"AfterACallInABlockBefore", R"(
 entry:
   %a = getelementptr i8, ptr %p, i64 8
   store volatile ptr %a, ptr %p
   br i1 %yes, label %one, label %two
 one:
   call void @use(ptr %p)
   br label %two
 two:
-  store volatile ptr %a, ptr %p
+  %0 = getelementptr i8, ptr %p, i64 8
+  store volatile ptr %0, ptr %p
   ret void)"},
        {"AfterACallInItsBlock", R"(
 entry:
   %a = getelementptr i8, ptr %p, i64 8
   store volatile ptr %a, ptr %p
   br i1 %yes, label %one, label %two
 one:
   store volatile i32 %way, ptr %p
   br label %three
 two:
   store volatile i64 %n, ptr %p
   br label %three
 three:
   call void @use(ptr %p)
-  store volatile ptr %a, ptr %p
+  %0 = getelementptr i8, ptr %p, i64 8
+  store volatile ptr %0, ptr %p
   ret void)"},
        {"NotAfterWhatIsNoCallInTheEnd", R"(
 entry:
   %a = getelementptr i8, ptr %p, i64 8
   store volatile ptr %a, ptr %p
   call void asm sideeffect "nop", ""()
   call void @llvm.sideeffect()
   store volatile ptr %a, ptr %p
   call void @use(ptr %p)
   ret void)"},
        {"AtTheEndOfTheWayToAPhi", R"(
 entry:
   %a = getelementptr i8, ptr %p, i64 8
   call void @use(ptr %a)
   br i1 %yes, label %one, label %two
 one:
   call void @use(ptr %p)
+  %0 = getelementptr i8, ptr %p, i64 8
   br label %two
 two:
-  %b = phi ptr [ %p, %entry ], [ %a, %one ]
+  %b = phi ptr [ %p, %entry ], [ %0, %one ]
   call void @use(ptr %b)
   ret void)"},
        {"NotForTwoWaysFromOneBlockToAPhi", R"(
 entry:
   %a = getelementptr i8, ptr %p, i64 8
   call void @use(ptr %a)
   switch i32 %way, label %three [
     i32 1, label %one
     i32 2, label %one
     i32 3, label %two
   ]
 one:
   %b = phi ptr [ %a, %entry ], [ %a, %entry ], [ %p, %two ]
   call void @use(ptr %b)
   br label %three
 two:
   call void @use(ptr %p)
   br label %one
 three:
   ret void)"},
        {"NotTheStepOfALoopWithoutACall", R"(
 entry:
   br label %loop
 loop:
   %i = phi ptr [ %p, %entry ], [ %a, %next ]
   %a = getelementptr i8, ptr %i, i64 8
   store volatile ptr %a, ptr %p
   %b = load volatile i32, ptr %i
   %c = icmp eq i32 %b, %way
   br i1 %c, label %end, label %next
 next:
   %d = load volatile i32, ptr %p
   %e = icmp eq i32 %d, %way
   br i1 %e, label %end, label %loop
 end:
   ret void)"},
        {"NotAfterTheCallOfAnEarlierTurn", R"(
 entry:
   br label %loop
 loop:
   %i = phi ptr [ %p, %entry ], [ %b, %loop ]
   %a = getelementptr i8, ptr %i, i64 8
   store volatile ptr %a, ptr %p
   %b = load volatile ptr, ptr %p
   %c = call i1 @call()
   br i1 %c, label %loop, label %end
 end:
   ret void)"},
        {"AfterACallInTheSameTurn", R"(
 entry:
   br label %loop
 loop:
   %i = phi ptr [ %p, %entry ], [ %b, %loop ]
   %a = getelementptr i8, ptr %i, i64 8
   store volatile ptr %a, ptr %p
   %c = call i1 @call()
-  store volatile ptr %a, ptr %i
+  %0 = getelementptr i8, ptr %i, i64 8
+  store volatile ptr %0, ptr %i
   %b = load volatile ptr, ptr %p
   br i1 %c, label %loop, label %end
 end:
   ret void)"},
        // The call costs more.
        {"AnArgumentInALoop", R"(
 entry:
-  %a = getelementptr i8, ptr %p, i64 8
   br label %loop
 loop:
-  call void @use(ptr %a)
+  %0 = getelementptr i8, ptr %p, i64 8
+  call void @use(ptr %0)
   %c = call i1 @call()
   br i1 %c, label %loop, label %end
 end:
   ret void)"},
        // Nor the argument then: it is held all the same.
        {"NothingElseInALoop", R"(
 entry:
   %a = getelementptr i8, ptr %p, i64 8
   br label %loop
 loop:
   call void @use(ptr %a)
   store volatile ptr %a, ptr %p
   %c = call i1 @call()
   br i1 %c, label %loop, label %end
 end:
   ret void)"},
        // LLVM does these itself.
        {"NotInAVariable", R"(
 entry:
   %v = alloca [9 x i64]
   %a = getelementptr inbounds nuw i8, ptr %v, i64 8
   call void @use(ptr %a)
   call void @use(ptr %a)
   ret void)"},
        // The base would be held in its place.
        {"NotIfItStaysAndNothingElseNeedsItsBase", R"(
 entry:
   %b = getelementptr i8, ptr %p, i64 %n
   store volatile ptr %b, ptr %p
   br i1 %yes, label %one, label %two
 one:
   store volatile ptr %b, ptr %p
   %a = getelementptr i8, ptr %b, i64 8
   store volatile ptr %a, ptr %p
   call void @use(ptr %p)
   store volatile ptr %a, ptr %p
   br label %two
 two:
   ret void)"},
        {"IfAnotherAddressNeedsItsBase", R"(
 entry:
   %b = getelementptr i8, ptr %p, i64 %n
   %a = getelementptr i8, ptr %b, i64 8
   %c = getelementptr i8, ptr %b, i64 16
   store volatile ptr %a, ptr %p
   call void @use(ptr %p)
-  store volatile ptr %a, ptr %p
+  %0 = getelementptr i8, ptr %b, i64 8
+  store volatile ptr %0, ptr %p
   store volatile i64 %n, ptr %c
   ret void)"},
        {"NotByAnyNumberOfBytes", R"(
 entry:
   %a = getelementptr i8, ptr %p, i64 %n
   call void @use(ptr %a)
   call void @use(ptr %a)
   ret void)"},
    }),
    CaseName());

class OptionTest : public testing::TestWithParam<NamedInput<std::string_view>> {
};

// A function that CalculatesAgain shows to change at -O1. The linker runs the
// pass for LTO.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(OptionTest, LeavesAllAddresses) {
  ASSERT_OK_AND_ASSIGN(Optimized optimized,
                       Optimize(R"(
declare void @use(ptr)
define void @f(ptr %p) {
  %a = getelementptr i8, ptr %p, i64 8
  call void @use(ptr %a)
  store ptr %a, ptr %p
  ret void
}
)",
                                {std::string(GetParam().input)}));
  ASSERT_EQ(optimized.wait_status, 0) << optimized.errors;
  EXPECT_THAT(absl::StrSplit(optimized.text, '\n'),
              Contains(HasSubstr("getelementptr i8, ptr %p, i64 8")).Times(1));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, OptionTest,
    testing::ValuesIn(std::vector<NamedInput<std::string_view>>{
        {"WithoutOptimization", "-O0"},
        {"BeforeThinLto", "-flto=thin"},
        {"BeforeFullLto", "-flto=full"},
    }),
    CaseName());

}  // namespace
}  // namespace bedrock
