// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The compiler with a pass that makes a mistake (testonly/mistakes.cc): the
// check has to find each, and has to end the compiler.
//
// No proof, and none tried: the check is a program over the data of LLVM, which
// is not in the source here.
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/sink_addresses/testonly/optimize.h"

namespace bedrock {
namespace {

using ::testing::HasSubstr;

// The pass makes the mistake that the function is named after. A variable of
// the source is in %q, as with -g, so the store has a name in the debug
// information.
absl::StatusOr<Optimized> OptimizeWith(std::string_view mistake) {
  return Optimize(absl::StrCat(R"(
@kind = external constant ptr
declare void @use(ptr)
declare void @use_number(double)
declare i64 @llvm.read_volatile_register.i64(metadata)
declare token @llvm.experimental.convergence.anchor()
declare i32 @__gxx_personality_v0(...)
define ptr @)",
                               mistake, R"((ptr %p, ptr %q, i1 %way, i32 %n,
                                double %d)
    personality ptr @__gxx_personality_v0 !dbg !2 {
entry:
  %variable = alloca ptr
  %a = getelementptr i8, ptr %p, i64 8
  notail call void @use(ptr %a), !known !0
  %stack = call i64 @llvm.read_volatile_register.i64(metadata !1)
  %sum = add i32 %n, 1
  store i32 %sum, ptr %q, !DIAssignID !3
    #dbg_assign(i32 %sum, !4, !DIExpression(), !3, ptr %q, !DIExpression(), !5)
  br i1 %way, label %one, label %two
one:
  invoke void @use(ptr %q) to label %two unwind label %pad
two:
  %r = phi ptr [ %a, %entry ], [ %q, %one ]
  call void @use(ptr %a)
  switch i32 %n, label %three [ i32 1, label %four
                                i32 2, label %five ]
three:
  ret ptr %r
four:
  %half = fmul double %d, 5.0e-1
  call void @use_number(double %half)
  ret ptr %q
five:
  call void @use(ptr %variable)
  ret ptr %p
pad:
  %l = landingpad { ptr, i32 } cleanup catch ptr @kind
  %token = call token @llvm.experimental.convergence.anchor()
  call void @use(ptr %p) convergent [ "convergencectrl"(token %token) ]
  resume { ptr, i32 } %l
}
!0 = !{}
!1 = !{!"rsp"}
!2 = distinct !DISubprogram(name: "f", type: !DISubroutineType(types: !0),
                            spFlags: DISPFlagDefinition, unit: !6)
!3 = distinct !DIAssignID()
!4 = !DILocalVariable(name: "v", scope: !2, type: !9)
!5 = !DILocation(scope: !2)
!6 = distinct !DICompileUnit(language: DW_LANG_C, file: !7,
                             emissionKind: FullDebug)
!7 = !DIFile(filename: "f.c", directory: "")
!8 = !{i32 2, !"Debug Info Version", i32 3}
!9 = !DIBasicType(name: "int", size: 32, encoding: DW_ATE_signed)
!llvm.dbg.cu = !{!6}
!llvm.module.flags = !{!8}
)"));
}

TEST(AddressCheckTest, AcceptsAnAddressThatIsCalculatedAgain) {
  ASSERT_OK_AND_ASSIGN(Optimized optimized, OptimizeWith("none"));
  EXPECT_EQ(optimized.wait_status, 0) << optimized.errors;
  EXPECT_THAT(optimized.text, HasSubstr("%0 = getelementptr"));
}

class MistakeTest
    : public testing::TestWithParam<NamedInput<std::string_view>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(MistakeTest, EndsTheCompiler) {
  ASSERT_OK_AND_ASSIGN(Optimized optimized, OptimizeWith(GetParam().name));
  EXPECT_NE(optimized.wait_status, 0);
  EXPECT_THAT(
      optimized.errors,
      HasSubstr(absl::StrCat("SinkAddresses changed what ", GetParam().name,
                             " does: ", GetParam().input)));
  EXPECT_EQ(optimized.text, "");
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, MistakeTest,
    testing::ValuesIn(std::vector<NamedInput<std::string_view>>{
        {"another_number_of_bytes", "another operand:"},
        {"another_base", "another operand:"},
        {"another_type", "another operand:"},
        {"another_promise", "another operand:"},
        {"no_step", "another operand:"},
        {"calculated_too_late", "Instruction does not dominate all uses!"},
        {"a_call_less", "another number of instructions"},
        {"a_call_twice", "another number of instructions"},
        {"another_order", "another instruction:  store"},
        {"the_other_way", "another operand:  br"},
        {"from_the_other_way", "another operand:  %r = phi"},
        {"another_argument", "another operand:"},
        {"another_overflow", "another instruction:  %sum = add nsw"},
        {"another_access", "another instruction:  store volatile"},
        {"without_what_is_known", "another instruction:"},
        {"another_kind_of_call", "another instruction:"},
        {"another_case", "another instruction:  switch"},
        {"another_rounding", "another instruction:  %half = fmul reassoc"},
        {"another_kind_of_tail", "another instruction:"},
        {"a_variable_for_arguments", "another instruction:  %variable ="},
        {"a_variable_for_errors", "another instruction:  %variable ="},
        {"unsaid_another_number_of_bytes", "another operand:"},
        {"unsaid_none", "the pass said that it changes nothing"},
        {"no_cleanup", "another instruction:  %l = landingpad"},
    }),
    CaseName());

}  // namespace
}  // namespace bedrock
