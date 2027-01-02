// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a call through a pointer may run, by where the pointer is from.
//
// No proof was tried, for the reason in ir_test.cc: each reads a program.
#include "bedrock/equivalence/targets.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

// @a and @two have their address taken, @b only where a case does it.
constexpr std::string_view kProgram = R"(
%struct.ops = type { i32, ptr }
%struct.other = type { ptr, i64 }
@keep = global [2 x ptr] [ptr @a, ptr @two]
declare void @outside(ptr)
define void @a(ptr %x) {
entry:
  ret void
}
define void @b(ptr %x) {
entry:
  ret void
}
define void @two(ptr %x, i32 %y) {
entry:
  ret void
}
define void @f(ptr %o, i1 %i, i64 %n) {
entry:
  %variable = alloca ptr
  %struct = alloca %struct.ops
  %slot = getelementptr %struct.ops, ptr %o, i32 0, i32 1
)";

// source: what clang 23 writes of `void *`, `int *` and others.
constexpr std::string_view kTags = R"(
!0 = !{!"Simple C++ TBAA"}
!1 = !{!"omnipotent char", !0, i64 0}
!2 = !{!"any pointer", !1, i64 0}
!3 = !{!"p1 int", !2, i64 0}
!4 = !{!"long", !1, i64 0}
!5 = !{!"ops", !4, i64 0, !3, i64 8}
!6 = !{!"any p2 pointer", !2, i64 0}
!11 = !{!1, !1, i64 0}
!12 = !{!2, !2, i64 0}
!13 = !{!3, !3, i64 0}
!14 = !{!4, !4, i64 0}
!15 = !{!5, !3, i64 8}
!16 = !{!6, !6, i64 0}
!17 = !{!1, !98, i64 0}
!7 = !{!"pid", !1, i64 0}
!18 = !{!7, !7, i64 0}
)";

// A table is entered at its third place, as clang does, and @_ZTV1x has @a and
// @b there.
constexpr std::string_view kTables = R"(
@_ZTV1x = constant { [4 x ptr] } { [4 x ptr] [ptr null, ptr @_ZTV1z, ptr @a, ptr @b] }
@_ZTV1y = constant { [3 x ptr] } { [3 x ptr] [ptr null, ptr null, ptr @c] }
@_ZTV1z = constant { [3 x ptr] } { [3 x ptr] [ptr null, ptr null, ptr @d] }
@_ZTV1l = external constant { [3 x ptr] }
define void @c(ptr %x) {
entry:
  ret void
}
define void @d(ptr %x) {
entry:
  ret void
}
!0 = !{!"Simple C++ TBAA"}
!1 = !{!"vtable pointer", !0, i64 0}
!2 = !{!1, !1, i64 0}
)";

constexpr std::string_view kVariable = R"(
@variable = global ptr @a
!1 = !{!"omnipotent char", !1, i64 0}
!3 = !{!"p1 int", !1, i64 0}
!13 = !{!3, !3, i64 0}
)";

struct Program {
  std::string_view body;     // the end of @f
  std::string_view targets;  // of each call through a pointer
  std::string_view more = {};
  bool is_whole = true;
  std::string_view call = "call void %p(ptr null)";
};

std::string Said(const CallTargets &targets) {
  return absl::StrCat(targets.functions.empty() ? "" : " ",
                      absl::StrJoin(targets.functions, " "),
                      targets.unlike.empty() ? "" : " unlike ",
                      absl::StrJoin(targets.unlike, " "),
                      targets.is_by_signature ? " by signature" : "",
                      targets.is_outside ? " outside" : "");
}

std::string AllTargets(const Module &module, bool is_whole) {
  ProgramTargets targets = TargetsIn(module, is_whole);
  std::vector<std::string> all;
  auto add = [&](const Function &function, const Block &block) {
    for (const Instruction &instruction : block.instructions) {
      auto call = targets.calls.find(&instruction);
      if (call == targets.calls.end()) continue;
      all.push_back(absl::StrCat(function.name, ":", Said(call->second)));
    }
  };
  for (const auto &[name, function] : module.functions) {
    for (const Block &block : function.blocks) add(function, block);
  }
  return absl::StrJoin(all, "; ");
}

class TargetsTest : public testing::TestWithParam<Program> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(TargetsTest, AreByWhereThePointerIsFrom) {
  auto [body, expected, more, is_whole, call] = GetParam();
  ASSERT_OK_AND_ASSIGN(Module module,
                       ParseModule(absl::StrCat(kProgram, body, "\n  ", call,
                                                "\n  ret void\n}\n", more)));
  EXPECT_EQ(AllTargets(module, is_whole), expected) << more << body;
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cells, TargetsTest,
    testing::Values(
        // A register.
        Program{.body = "  %p = select i1 %i, ptr @a, ptr @b",
                .targets = "f: a b"},
        // A variable.
        Program{.body = R"(  store ptr @b, ptr %variable
  %p = load ptr, ptr %variable)",
                .targets = "f: b"},
        // A member, of whatever object.
        Program{
            .body =
                R"(  %set = getelementptr %struct.ops, ptr %struct, i32 0, i32 1
  store ptr @b, ptr %set
  %p = load ptr, ptr %slot)",
            .targets = "f: b"},
        // What a variable of the program begins with.
        Program{.body = "  %p = load ptr, ptr %slot",
                .targets = "f: b",
                .more = "@table = global [1 x %struct.ops] [%struct.ops { i32 "
                        "0, ptr @b }]"},
        // Nothing is stored there.
        Program{.body = "  %p = load ptr, ptr %slot", .targets = "f:"},
        // Numbers are no function.
        Program{
            .body = R"(  %one = extractelement <2 x i64> <i64 1, i64 2>, i64 0
  %p = inttoptr i64 %one to ptr)",
            .targets = "f:"},
        // Exchanged, in both directions.
        Program{.body = R"(  store ptr @b, ptr %variable
  %p = atomicrmw xchg ptr %variable, ptr null seq_cst)",
                .targets = "f: b"},
        Program{
            .body =
                R"(  %old = cmpxchg ptr %variable, ptr null, ptr @b seq_cst seq_cst
  %p = load ptr, ptr %variable)",
            .targets = "f: b"},
        // A variable whose own address goes on: to a call, to memory, by an
        // exchange, by what is chosen, and in what another variable begins
        // with.
        Program{.body = R"(  call void @a(ptr %variable)
  %p = load ptr, ptr %variable)",
                .targets = "f: a by signature"},
        Program{.body = R"(  store ptr %variable, ptr %o
  %p = load ptr, ptr %variable)",
                .targets = "f: a by signature"},
        Program{.body = R"(  %old = atomicrmw xchg ptr %o, ptr %variable seq_cst
  %p = load ptr, ptr %variable)",
                .targets = "f: a by signature"},
        Program{.body = R"(  %at = select i1 %i, ptr %variable, ptr %o
  store ptr @b, ptr %at
  %p = load ptr, ptr %variable)",
                .targets = "f: a b by signature"},
        Program{.body = "  %p = load ptr, ptr @v",
                .targets = "f: a by signature",
                .more = R"(@v = global ptr null
@to = global ptr @v)"},
        // The address of a struct is that of its first member only in a
        // constant.
        Program{.body = R"(  call void @a(ptr @v)
  %p = load ptr, ptr @v)",
                .targets = "f: a by signature",
                .more = "@v = global %struct.other zeroinitializer"},
        Program{.body = R"(  %v = alloca %struct.other
  call void @a(ptr %v)
  %at = getelementptr %struct.other, ptr %v, i32 0, i32 0
  %p = load ptr, ptr %at)",
                .targets = "f:"},
        // LLVM keeps nothing of what it is told.
        Program{.body = R"(  call void @llvm.lifetime.start.p0(ptr %variable)
  %p = load ptr, ptr %variable)",
                .targets = "f:",
                .more = "declare void @llvm.lifetime.start.p0(ptr)"},
        // Nobody keeps what is compared, and a small number is no address.
        Program{.body = R"(  %c = icmp eq ptr %variable, %o
  store i32 0, ptr %struct
  %small = load i32, ptr %struct
  %p = load ptr, ptr %variable)",
                .targets = "f:"},
        // A place that nothing names.
        Program{.body = "  %p = load ptr, ptr %o",
                .targets = "f: a by signature"},
        // A variable whose type has no name counts for each load.
        Program{.body = "  %p = load ptr, ptr %slot",
                .targets = "f: b",
                .more = "@table = global { i32, ptr } { i32 0, ptr @b }"},
        // Not so a table of virtual functions, as no load names it.
        Program{
            .body = "  %p = load ptr, ptr %slot",
            .targets = "f:",
            .more = R"(@_ZTV1x = constant { [1 x ptr] } { [1 x ptr] [ptr @b] }
@_ZTC1x0_1y = constant { [1 x ptr] } { [1 x ptr] [ptr @b] })"},
        Program{
            .body = R"(  %table = load ptr, ptr %o
  %p = load ptr, ptr %table)",
            .targets = "f: a b by signature",
            .more =
                "@_ZTV1x = constant { [1 x ptr] } { [1 x ptr] [ptr @b] }"}));

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    VirtualFunctions, TargetsTest,
    testing::Values(
        // What lies at that number in the tables that an object may have.
        Program{
            .body =
                R"(  store ptr getelementptr inbounds ({ [4 x ptr] }, ptr @_ZTV1x, i32 0, i32 0, i32 2), ptr %o, !tbaa !2
  %table = load ptr, ptr %o, !tbaa !2
  %at = getelementptr inbounds ptr, ptr %table, i64 1
  %p = load ptr, ptr %at)",
            .targets = "f: b",
            .more = kTables},
        Program{
            .body =
                R"(  store ptr getelementptr inbounds ({ [4 x ptr] }, ptr @_ZTV1x, i32 0, i32 0, i32 2), ptr %o, !tbaa !2
  store ptr getelementptr inbounds ({ [3 x ptr] }, ptr @_ZTV1y, i32 0, i32 0, i32 2), ptr %slot, !tbaa !2
  %table = load ptr, ptr %o, !tbaa !2
  store ptr %table, ptr %slot, !tbaa !2
  store ptr @a, ptr %slot, !tbaa !2
  %again = load ptr, ptr %table
  %p = load ptr, ptr %table)",
            .targets = "f: a c",
            .more = kTables},
        // A table of any name, once it is an object's.
        Program{.body = R"(  store ptr @mine, ptr %o, !tbaa !2
  %table = load ptr, ptr %o, !tbaa !2
  %p = load ptr, ptr %table)",
                .targets = "f: b",
                .more = R"(@mine = constant [1 x ptr] [ptr @b]
!1 = !{!"vtable pointer", !1, i64 0}
!2 = !{!1, !1, i64 0})"},
        // It is given on, by a variable and where a function has several.
        Program{
            .body =
                R"(  store ptr getelementptr inbounds ({ [3 x ptr] }, ptr @_ZTV1y, i32 0, i32 0, i32 2), ptr %variable
  %table = load ptr, ptr %o, !tbaa !2
  %p = load ptr, ptr %table)",
            .targets = "f: c",
            .more = kTables},
        Program{
            .body =
                R"(  %entry = select i1 %i, ptr getelementptr inbounds ({ [3 x ptr] }, ptr @_ZTV1y, i32 0, i32 0, i32 2), ptr null
  %table = load ptr, ptr %o, !tbaa !2
  %p = load ptr, ptr %table)",
            .targets = "f: c",
            .more = kTables},
        // So it is as a part of a value.
        Program{
            .body =
                R"(  store { ptr } { ptr getelementptr inbounds ({ [3 x ptr] }, ptr @_ZTV1y, i32 0, i32 0, i32 2) }, ptr %variable
  %table = load ptr, ptr %o, !tbaa !2
  %p = load ptr, ptr %table)",
            .targets = "f: c",
            .more = kTables},
        // In two steps, and as a number. @_ZTV1z is entered at its beginning.
        Program{
            .body =
                R"(  store ptr getelementptr inbounds ({ [4 x ptr] }, ptr @_ZTV1x, i32 0, i32 0, i32 1), ptr %o, !tbaa !2
  %table = load ptr, ptr %o, !tbaa !2
  %at = getelementptr inbounds ptr, ptr %table, i64 1
  %next = getelementptr inbounds ptr, ptr %at, i64 1
  %number = load i64, ptr %next
  %p = inttoptr i64 %number to ptr)",
            .targets = "f: b d",
            .more = kTables},
        // A class with a virtual base has its tables in another one.
        Program{
            .body = R"(  %table = load ptr, ptr %o, !tbaa !2
  %p = load ptr, ptr %table)",
            .targets = "f: b",
            .more =
                R"(@_ZTT1x = constant [1 x ptr] [ptr getelementptr inbounds ({ [2 x ptr] }, ptr @_ZTC1x0_1y, i32 0, i32 0, i32 1)]
@_ZTC1x0_1y = constant { [2 x ptr] } { [2 x ptr] [ptr @a, ptr @b] }
!1 = !{!"vtable pointer", !1, i64 0}
!2 = !{!1, !1, i64 0})"},
        // Its address is computed, so it may be entered anywhere.
        Program{.body = R"(  %entry = getelementptr i8, ptr @_ZTV1x, i64 %n
  %table = load ptr, ptr %o, !tbaa !2
  %p = load ptr, ptr %table)",
                .targets = "f: a b",
                .more = kTables},
        // A library has this one.
        Program{
            .body =
                R"(  store ptr getelementptr inbounds ({ [3 x ptr] }, ptr @_ZTV1l, i32 0, i32 0, i32 2), ptr %o, !tbaa !2
  %table = load ptr, ptr %o, !tbaa !2
  %p = load ptr, ptr %table)",
            .targets = "f: a b c d by signature outside",
            .more = kTables},
        // It has no such number.
        Program{
            .body =
                R"(  store ptr getelementptr inbounds ({ [3 x ptr] }, ptr @_ZTV1l, i32 0, i32 0, i32 2), ptr %o, !tbaa !2
  %table = load ptr, ptr %o, !tbaa !2
  %at = getelementptr inbounds ptr, ptr %table, i64 1
  %p = load ptr, ptr %at)",
            .targets = "f:",
            .more = kTables},
        // One that can change.
        Program{.body = R"(  store ptr @_ZTV1v, ptr %o, !tbaa !2
  %table = load ptr, ptr %o, !tbaa !2
  %p = load ptr, ptr %table)",
                .targets = "f: a b by signature outside",
                .more = R"(@_ZTV1v = global { [1 x ptr] } { [1 x ptr] [ptr @b] }
!1 = !{!"vtable pointer", !1, i64 0}
!2 = !{!1, !1, i64 0})"},
        // It is not known which number, by one that is computed, by one of
        // another size, by two and by two functions at once. Then it may be
        // one of a library's table, too.
        Program{.body = R"(  store ptr @_ZTV1y, ptr %o, !tbaa !2
  %table = load ptr, ptr %o, !tbaa !2
  %at = getelementptr inbounds ptr, ptr %table, i64 %n
  %p = load ptr, ptr %at)",
                .targets = "f: a b c d by signature outside",
                .more = kTables},
        Program{.body = R"(  store ptr @_ZTV1y, ptr %o, !tbaa !2
  %table = load ptr, ptr %o, !tbaa !2
  %at = getelementptr inbounds ptr, ptr %table, i32 -1
  %p = load ptr, ptr %at)",
                .targets = "f: a b c d by signature outside",
                .more = kTables},
        Program{.body = R"(  store ptr @_ZTV1y, ptr %o, !tbaa !2
  %table = load ptr, ptr %o, !tbaa !2
  %at = getelementptr inbounds [2 x ptr], ptr %table, i64 0, i64 1
  %p = load ptr, ptr %at)",
                .targets = "f: a b c d by signature outside",
                .more = kTables},
        Program{.body = R"(  store ptr @_ZTV1y, ptr %o, !tbaa !2
  %table = load ptr, ptr %o, !tbaa !2
  %both = load { ptr, ptr }, ptr %table
  %p = extractvalue { ptr, ptr } %both, 0)",
                .targets = "f: a b c d by signature outside",
                .more = kTables},
        // Nothing says that it is from an object.
        Program{.body = R"(  store ptr @_ZTV1y, ptr %o
  %table = load ptr, ptr %o
  %p = load ptr, ptr %table)",
                .targets = "f: a b c d by signature outside",
                .more = kTables},
        // Someone else may have code for the program, and tables.
        Program{.body = R"(  store ptr @_ZTV1y, ptr %o, !tbaa !2
  %table = load ptr, ptr %o, !tbaa !2
  %p = load ptr, ptr %table)",
                .targets = "f: a b c d by signature outside",
                .more = kTables,
                .is_whole = false}));

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Signatures, TargetsTest,
    testing::Values(
        // A pointer and a number of its width, as a cast in C may have it.
        Program{.body = "  %p = select i1 %i, ptr @number, ptr @a",
                .targets = "f: a number",
                .more = R"(define void @number(i64 %x) {
entry:
  ret void
})"},
        // Another width, and a number that goes in another register.
        Program{.body = "  %p = select i1 %i, ptr @small, ptr @real",
                .targets = "f: unlike real small",
                .more = R"(define void @small(i32 %x) {
entry:
  ret void
}
define void @real(double %x) {
entry:
  ret void
})"},
        // More arguments than it takes, as a call in C without a prototype may
        // have, and less.
        Program{.body = "  %p = select i1 %i, ptr @a, ptr @two",
                .targets = "f: a two",
                .call = "call void (...) %p(ptr null, i32 0)"},
        Program{.body = "  %p = select i1 %i, ptr @a, ptr @two",
                .targets = "f: a unlike two"},
        // Any number of them.
        Program{.body = "  %p = select i1 %i, ptr @any, ptr @b",
                .targets = "f: any b",
                .more = R"(define void @any(ptr %x, ...) {
entry:
  ret void
})",
                .call = "call void (ptr, ...) %p(ptr null, double 0.0)"},
        // A place for the result, and a struct on the stack.
        Program{.body = "  %p = select i1 %i, ptr @result, ptr @a",
                .targets = "f: result unlike a",
                .more = R"(define void @result(ptr sret(%struct.ops) %x) {
entry:
  ret void
})",
                .call = "call void %p(ptr sret(%struct.ops) null)"},
        Program{.body = "  %p = select i1 %i, ptr @copy, ptr @a",
                .targets = "f: a unlike copy",
                .more = R"(define void @copy(ptr byval(%struct.ops) %x) {
entry:
  ret void
})"},
        // How a struct that is no memory is given is not known here.
        Program{.body = "  %p = select i1 %i, ptr @pair, ptr @a",
                .targets = "f: a pair",
                .more = R"(define void @pair({ i64, i32 } %x) {
entry:
  ret void
})"},
        Program{.body = "  %p = select i1 %i, ptr @a, ptr @two",
                .targets = "f: a unlike two",
                .call = "call void %p({ i64, i32 } zeroinitializer)"}));

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Outside, TargetsTest,
    testing::Values(
        // A table with a slot that a module may fill.
        Program{.body = "  %p = load ptr, ptr getelementptr (%struct.ops, ptr "
                        "@v, i32 0, i32 1)",
                .targets = "f: a b by signature outside",
                .more = "@v = global %struct.ops { i32 0, ptr @b }",
                .is_whole = false},
        // A variable of a function has no name there.
        Program{.body = R"(  store ptr @b, ptr %variable
  %p = load ptr, ptr %variable)",
                .targets = "f: b",
                .is_whole = false},
        // One that is defined outside, and what is given to there.
        Program{.body = "  %p = load ptr, ptr %slot",
                .targets = "f: a by signature outside",
                .more = "@v = external global %struct.ops"},
        Program{.body = R"(  call void @outside(ptr %struct)
  %p = load ptr, ptr %slot)",
                .targets = "f: a by signature outside"},
        Program{
            .body = R"(  call void %o(ptr %struct)
  %p = load ptr, ptr %slot)",
            .targets = "f: a by signature outside; f: a by signature outside"},
        Program{
            .body = R"(  call void asm "", "*m"(ptr elementtype(ptr) %variable)
  %p = load ptr, ptr %variable)",
            .targets = "f: a by signature outside"}));

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Calls, TargetsTest,
    testing::Values(
        // What the callers give, if each calls it by its name.
        Program{.body = "  call void @g(ptr @b)",
                .targets = "g: b",
                .more = R"(define void @g(ptr %p) {
entry:
  call void %p(ptr null)
  ret void
})",
                .call = ""},
        // Not if its address is taken, if nobody is known to call it, or if
        // someone outside may.
        Program{.body = "  call void @g(ptr @b)",
                .targets = "g: a b g by signature outside",
                .more = R"(@v = global ptr @g
define void @g(ptr %p) {
entry:
  call void %p(ptr null)
  ret void
})",
                .call = ""},
        Program{.body = "  ",
                .targets = "g: a by signature outside",
                .more = R"(define void @g(ptr %p) {
entry:
  call void %p(ptr null)
  ret void
})",
                .call = ""},
        Program{.body = "  call void @g(ptr @b)",
                .targets = "g: a b by signature outside",
                .more = R"(define void @g(ptr %p) {
entry:
  call void %p(ptr null)
  ret void
})",
                .is_whole = false,
                .call = ""},
        // A register may have the name of a function that is called so, too.
        Program{.body = "  %b = load ptr, ptr %slot",
                .targets = "f: a",
                .more = "@table = global %struct.ops { i32 0, ptr @a }",
                .call = "call void %b(ptr null)"},
        // What it gives back.
        Program{.body = "  %p = call ptr @choose(ptr @b)",
                .targets = "f: b",
                .more = R"(define ptr @choose(ptr %x) {
entry:
  ret ptr %x
})"},
        // Not through a pointer, or by someone outside.
        Program{.body = R"(  %q = select i1 %i, ptr @choose, ptr @choose
  %p = call ptr %q())",
                .targets = "f: choose; f: a b choose by signature outside",
                .more = R"(define ptr @choose() {
entry:
  ret ptr @b
})"},
        Program{.body = "  %p = call ptr @signal(ptr null)",
                .targets = "f: a by signature outside",
                .more = "declare ptr @signal(ptr)"},
        // From a table of no known length that someone outside has, but not
        // from one of small numbers.
        Program{.body = R"(  %at = getelementptr ptr, ptr @table, i64 %n
  %p = load ptr, ptr %at)",
                .targets = "f: a by signature outside",
                .more = "@table = external constant [0 x ptr]"},
        Program{.body = R"(  %at = getelementptr ptr, ptr @table, i64 %n
  %p = load ptr, ptr %at)",
                .targets = "f: a by signature",
                .more = "@table = external constant [5 x i32]"},
        // By a number that is not known, from a table that only a library has.
        Program{.body = R"(  %table = load ptr, ptr %o, !tbaa !2
  %at = getelementptr ptr, ptr %table, i64 %n
  %next = getelementptr ptr, ptr %at, i64 1
  %p = load ptr, ptr %next)",
                .targets = "f: a by signature outside",
                .more = R"(!1 = !{!"vtable pointer", !1, i64 0}
!2 = !{!1, !1, i64 0})"},
        // What someone outside gives a function that takes any number of
        // arguments.
        Program{.body = "",
                .targets = "g: a g by signature outside",
                .more = R"(@v = global ptr @g
define void @g(ptr %list, ...) {
entry:
  %at = load ptr, ptr %list
  %p = load ptr, ptr %at
  call void %p(ptr null)
  ret void
})",
                .call = ""},
        // The number beside it is from no place of an address.
        Program{.body = R"(  %pair = alloca { ptr, i32 }
  store ptr @b, ptr %pair
  %both = load { ptr, i32 }, ptr %pair
  %p = extractvalue { ptr, i32 } %both, 0)",
                .targets = "f: b"}));

struct Granted {
  std::string_view body;
  std::string_view assumed;
  std::string_view more = {};
  std::string_view call = {};
};

class GrantedTest : public testing::TestWithParam<Granted> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(GrantedTest, IsSaid) {
  auto [body, assumed, more, call] = GetParam();
  ASSERT_OK_AND_ASSIGN(Module module,
                       ParseModule(absl::StrCat(kProgram, body, "\n  ", call,
                                                "\n  ret void\n}\n", more)));
  EXPECT_EQ(absl::StrJoin(TargetsIn(module, true).assumed, ", "), assumed);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Types, GrantedTest,
    testing::Values(
        // It is the address of a number, also as a member.
        Granted{.body = "  store ptr @b, ptr %o, !tbaa !13",
                .assumed = "pointer types, types",
                .more = kTags},
        Granted{.body = "  store ptr @b, ptr %o, !tbaa !15",
                .assumed = "pointer types, types",
                .more = kTags},
        // It is a number.
        Granted{.body = "  store ptr @b, ptr %o, !tbaa !14",
                .assumed = "types",
                .more = kTags},
        // Its name only begins like one.
        Granted{.body = "  store ptr @b, ptr %o, !tbaa !18",
                .assumed = "types",
                .more = kTags},
        // That of anything, or of a function, or what may be used by any type.
        Granted{.body = "  store ptr @b, ptr %o, !tbaa !12",
                .assumed = "address f",
                .more = kTags},
        Granted{.body = "  store ptr @b, ptr %o, !tbaa !16",
                .assumed = "address f",
                .more = kTags},
        Granted{.body = "  store ptr @b, ptr %o, !tbaa !11",
                .assumed = "address f",
                .more = kTags},
        // The text says nothing of the type.
        Granted{.body = "  store ptr @b, ptr %o, !tbaa !17",
                .assumed = "address f",
                .more = kTags},
        Granted{.body = "  store ptr @b, ptr %o, !tbaa !99",
                .assumed = "address f",
                .more = kTags},
        // It is none of a function.
        Granted{.body = "  store ptr null, ptr %o, !tbaa !13",
                .assumed = "",
                .more = kTags},
        // An object has a table as the program has it.
        Granted{.body = R"(  %table = load ptr, ptr %o, !tbaa !2
  %p = load ptr, ptr %table)",
                .assumed = "library objects, tables",
                .more = kTables},
        Granted{.body = "  %table = load ptr, ptr %o, !tbaa !2",
                .assumed = "library objects",
                .more = kTables},
        // Also if the program names none, and it is not known which number.
        Granted{.body = R"(  %table = load ptr, ptr %o, !tbaa !2
  %at = getelementptr ptr, ptr %table, i64 %n
  %p = load ptr, ptr %at)",
                .assumed = "library objects, tables",
                .more = R"(!1 = !{!"vtable pointer", !1, i64 0}
!2 = !{!1, !1, i64 0})"}));

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Types, TargetsTest,
    testing::Values(
        // What is loaded by the same type may be from there.
        Program{.body = R"(  store ptr @b, ptr %o, !tbaa !13
  %p = load ptr, ptr %slot, !tbaa !13)",
                .targets = "f: b",
                .more = kTags},
        // Not by another one.
        Program{.body = R"(  store ptr @b, ptr %o, !tbaa !13
  %p = load ptr, ptr %slot, !tbaa !14)",
                .targets = "f:",
                .more = kTags},
        Program{.body = R"(  store ptr @b, ptr %o, !tbaa !13
  %p = load ptr, ptr %slot, !tbaa !12)",
                .targets = "f:",
                .more = kTags},
        // By any type it may.
        Program{.body = R"(  store ptr @b, ptr %o, !tbaa !13
  %p = load ptr, ptr %slot, !tbaa !11)",
                .targets = "f: b",
                .more = kTags},
        Program{.body = R"(  store ptr @b, ptr %o, !tbaa !13
  %p = load ptr, ptr %slot)",
                .targets = "f: b",
                .more = kTags},
        // A variable that no struct is has no other name here, but a struct
        // and what all functions can name may.
        Program{.body = R"(  store ptr @b, ptr %o, !tbaa !13
  store ptr @a, ptr %variable
  %p = load ptr, ptr %variable)",
                .targets = "f: a",
                .more = kTags},
        Program{.body = R"(  %pair = alloca { ptr, i32 }
  store ptr @b, ptr %o, !tbaa !13
  store ptr @a, ptr %pair
  %p = load ptr, ptr %pair)",
                .targets = "f: a b",
                .more = kTags},
        Program{.body = R"(  store ptr @b, ptr %o, !tbaa !13
  %p = load ptr, ptr @variable)",
                .targets = "f: a b",
                .more = kVariable}));

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Each, GrantedTest,
    testing::Values(
        // An address of a function goes to a place that nothing names.
        Granted{.body = "  store ptr @b, ptr %o", .assumed = "address f"},
        // Not so here: a member, and null.
        Granted{.body = R"(  store ptr @b, ptr %slot
  store ptr null, ptr %o)",
                .assumed = ""},
        // What a function with any number of them gets besides its parameters
        // is in memory.
        Granted{.body = "  call void (ptr, ...) @any(ptr @b, ptr null)",
                .assumed = "",
                .more = R"(define void @any(ptr %x, ...) {
entry:
  ret void
})"},
        Granted{.body = "  call void (ptr, ...) @any(ptr null, ptr @b)",
                .assumed = "address f",
                .more = R"(define void @any(ptr %x, ...) {
entry:
  ret void
})"},
        // Someone outside may call @g by its name too, and give it another one.
        // That matters if it is called, or stored where nothing names it.
        Granted{.body = "  call void @g(ptr @b)",
                .assumed = "callers g",
                .more = R"(define void @g(ptr %p) {
entry:
  call void %p(ptr null)
  ret void
})"},
        Granted{.body = "  call void @g(ptr null)",
                .assumed = "callers g",
                .more = R"(define void @g(ptr %p) {
entry:
  store ptr %p, ptr %p
  ret void
})"},
        Granted{.body = "  call void @g(ptr @b)",
                .assumed = "",
                .more = R"(define void @g(ptr %p) {
entry:
  %c = icmp eq ptr %p, null
  ret void
})"},
        // Not if what it is given is not known anyway.
        Granted{.body = "  %q = call ptr @signal()\n  call void @g(ptr %q)",
                .assumed = "",
                .more = R"(declare ptr @signal()
define void @g(ptr %p) {
entry:
  call void %p(ptr null, i32 0)
  ret void
})"},
        // Nobody can name this one, but by another name or in assembly.
        Granted{.body = "  call void @g(ptr @b)",
                .assumed = "",
                .more = R"(define internal void @g(ptr %p) {
entry:
  call void %p(ptr null)
  ret void
})"},
        Granted{.body = "  call void @g(ptr @b)",
                .assumed = "callers g",
                .more = R"(@other = alias void (ptr), ptr @g
define internal void @g(ptr %p) {
entry:
  call void %p(ptr null)
  ret void
})"},
        Granted{.body = "  call void @g(ptr @b)",
                .assumed = "callers g",
                .more = R"(define internal void @g(ptr %p) {
entry:
  call void asm sideeffect "call g\0A", ""()
  call void %p(ptr null)
  ret void
})"},
        // Also in what stands outside of all functions.
        Granted{.body = "  call void @g(ptr @b)",
                .assumed = "callers g",
                .more = R"(module asm "jmp g"
define internal void @g(ptr %p) {
entry:
  call void %p(ptr null)
  ret void
})"},
        // The same for a variable.
        Granted{.body = "  %p = load ptr, ptr @v",
                .assumed = "variable v",
                .more = "@v = global ptr @b",
                .call = "call void %p(ptr null, i32 0)"},
        Granted{.body = "  %p = load ptr, ptr @v",
                .assumed = "",
                .more = "@v = private global ptr @b",
                .call = "call void %p(ptr null, i32 0)"},
        Granted{.body = "  %p = load ptr, ptr @v",
                .assumed = "",
                .more = "@v = constant ptr @b",
                .call = "call void %p(ptr null, i32 0)"},
        Granted{.body = R"(  call void asm sideeffect "incq v", ""()
  %p = load ptr, ptr @v)",
                .assumed = "variable v",
                .more = "@v = internal global ptr @b",
                .call = "call void %p(ptr null, i32 0)"},
        Granted{.body = "  %p = load ptr, ptr @v",
                .assumed = "variable v",
                .more = R"(@v = internal global ptr @b
@other = alias ptr, ptr @v)",
                .call = "call void %p(ptr null, i32 0)"},
        // So it is if nothing in it has a name.
        Granted{.body = R"(  %at = getelementptr ptr, ptr @v, i64 %n
  %p = load ptr, ptr %at)",
                .assumed = "library objects, variable v",
                .more = "@v = global { ptr, i64 } { ptr @b, i64 0 }",
                .call = "call void %p(ptr null, i32 0)"},
        // A library may give the address of an object that it made, with one of
        // its own functions.
        Granted{.body = R"(  %ops = call ptr @library_ops()
  %at = getelementptr %struct.ops, ptr %ops, i32 0, i32 1
  %p = load ptr, ptr %at)",
                .assumed = "library objects",
                .more = "declare ptr @library_ops()",
                .call = "call void %p(ptr null)"},
        // Or have it in a variable of bytes, or in code.
        Granted{.body = "  %p = load ptr, ptr @bytes",
                .assumed = "library objects",
                .more = "@bytes = external global [64 x i8]"},
        Granted{.body = "  %p = load ptr, ptr @b",
                .assumed = "library objects"},
        // Or keep that of an object of the program, and store it later.
        Granted{.body = R"(  store ptr @object, ptr @slot
  call void @library_tick()
  %p = load ptr, ptr getelementptr (i8, ptr @object, i64 8))",
                .assumed = "library objects",
                .more = R"(@slot = external global ptr
@object = internal global %struct.ops zeroinitializer
declare void @library_tick())",
                .call = "call void %p(ptr null)"},
        Granted{.body = R"(  store ptr %variable, ptr @slot
  call void @library_tick()
  %p = load ptr, ptr %variable)",
                .assumed = "library objects",
                .more = R"(@slot = external global ptr
declare void @library_tick())"},
        // The number beside an address is no cell, and has none.
        Granted{.body = R"(  %pair = alloca { ptr, i32 }
  %both = call { ptr, i32 } @signal()
  store { ptr, i32 } %both, ptr %pair)",
                .assumed = "",
                .more = "declare { ptr, i32 } @signal()"},
        Granted{.body = R"(  %pair = alloca { i32, ptr }
  %both = call { i32, ptr } @signal()
  store { i32, ptr } %both, ptr %pair)",
                .assumed = "",
                .more = "declare { i32, ptr } @signal()"},
        Granted{.body = R"(  %both = call [2 x ptr] @signal()
  store [2 x ptr] %both, ptr %o)",
                .assumed = "address f",
                .more = "declare [2 x ptr] @signal()"},
        Granted{.body = R"(  %both = call { i32, ptr } @signal()
  store { i32, ptr } %both, ptr %o)",
                .assumed = "address f",
                .more = "declare { i32, ptr } @signal()"},
        // A copy goes there. What has no address of a function may.
        Granted{
            .body = "  call void @llvm.memcpy.p0.p0.i64(ptr %o, ptr %struct, "
                    "i64 16, i1 false)",
            .assumed = "copy f",
            .more = "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)"},
        Granted{
            .body =
                R"(  call void @llvm.memcpy.p0.p0.i64(ptr %struct, ptr %o, i64 16, i1 false)
  call void @llvm.memcpy.p0.p0.i64(ptr %o, ptr @text, i64 8, i1 false))",
            .assumed = "",
            .more = R"(@text = constant [8 x i8] zeroinitializer
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1))"},
        Granted{.body = "  call void @llvm.memmove.p0.p0.i64(ptr %o, ptr "
                        "@text, i64 8, i1 false)",
                .assumed = "copy f",
                .more = R"(@text = global [8 x i8] zeroinitializer
declare void @llvm.memmove.p0.p0.i64(ptr, ptr, i64, i1))"},
        Granted{.body = "  call void @llvm.memcpy.p0.p0.i64(ptr %o, ptr "
                        "@table, i64 16, i1 false)",
                .assumed = "copy f",
                .more = R"(@table = constant %struct.ops { i32 0, ptr @b }
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1))"},
        // A register may have the name of a constant.
        Granted{.body = R"(  %text = load ptr, ptr %o
  call void @llvm.memcpy.p0.p0.i64(ptr %o, ptr %text, i64 8, i1 false))",
                .assumed = "copy f, library objects",
                .more = R"(@text = constant [8 x i8] zeroinitializer
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1))"},
        // From the code of a function.
        Granted{.body = "  call void @llvm.memcpy.p0.p0.i64(ptr %o, ptr @b, "
                        "i64 8, i1 false)",
                .assumed = "copy f",
                .more = "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, "
                        "i1)"},
        // Who is outside gets memory, by a name, in assembly and by a pointer.
        Granted{.body = "  call void @keep(ptr %variable)",
                .assumed = "outside keep"},
        Granted{.body = R"(  call void @outside(ptr %variable)
  call void @outside(ptr @v))",
                .assumed = "outside outside",
                .more = "@v = global ptr null"},
        Granted{.body = R"(  call void asm "", "r"(ptr %variable))",
                .assumed = "assembly f"},
        Granted{.body = "  %p = load ptr, ptr %o",
                .assumed = "arguments f, library objects, pointer f",
                .call = "call void %p(ptr %variable)"},
        // No memory, or none that can change.
        Granted{.body = R"(  call void @outside(ptr null)
  call void @outside(ptr @b)
  call void @outside(ptr @text)
  call void @number(i64 %n))",
                .assumed = "",
                .more = R"(declare void @number(i64)
@text = constant [8 x i8] zeroinitializer)"},
        // Another function is left out, as it takes other arguments.
        Granted{.body = "  %p = select i1 %i, ptr @a, ptr @two",
                .assumed = "arguments f",
                .call = "call void %p(ptr null)"},
        Granted{.body = "  %p = select i1 %i, ptr @a, ptr @b",
                .assumed = "",
                .call = "call void %p(ptr null)"}));
TEST(TargetsWeakTest, RestsOnNoOtherDefinition) {
  ASSERT_OK_AND_ASSIGN(Module module,
                       ParseProgram("define weak void @hook() {\nentry:\n"
                                    "  ret void\n}\n"));
  EXPECT_EQ(absl::StrJoin(TargetsIn(module, true).assumed, ", "), "weak hook");
}

// One function that is not read may store anything.
TEST(TargetsUnreadTest, IsNotWhole) {
  std::array<std::string, 1> entries = {"f"};
  ASSERT_OK_AND_ASSIGN(Module module,
                       ParseWhatIsKnown(absl::StrCat(kProgram, R"(
  store ptr @keep, ptr %o
  call void @odd(ptr null)
  %p = load ptr, ptr %slot
  call void %p(ptr null)
  ret void
}
define void @odd(ptr %x) {
entry:
  unheard of
  ret void
})"),
                                        entries));
  EXPECT_EQ(AllTargets(module, true), "f: a unlike two by signature outside");
}

}  // namespace
}  // namespace bedrock
