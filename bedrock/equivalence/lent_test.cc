// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which functions are lent, by what is stored beside their address.
//
// No proof was tried, for the reason in ir_test.cc: each reads a program.
#include "bedrock/equivalence/lent.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::ElementsAre;
using ::testing::EndsWith;
using ::testing::HasSubstr;

// @make puts the address of @run and the one that it is given in a struct.
constexpr std::string_view kProgram = R"(
%class.ref = type { ptr, ptr, i64 }
%class.two = type { %class.ref, %class.ref }
declare void @outside(ptr)
declare i32 @llvm.coro.id(i32, ptr, ptr, ptr)
declare void @llvm.lifetime.start.p0(ptr)
define internal void @run(ptr %x) {
entry:
  ret void
}
define internal void @make(ptr %this, ptr %f) {
entry:
  %this.addr = alloca ptr
  %f.addr = alloca ptr
  call void @llvm.lifetime.start.p0(ptr %f.addr)
  store ptr %this, ptr %this.addr
  store ptr %f, ptr %f.addr
  %this1 = load ptr, ptr %this.addr
  %run = getelementptr %class.ref, ptr %this1, i32 0, i32 1
  store ptr @run, ptr %run
  %0 = load ptr, ptr %f.addr
  %ptr = getelementptr %class.ref, ptr %this1, i32 0, i32 0
  store ptr %0, ptr %ptr
  ret void
}
)";
// A function that has the variable.
constexpr std::string_view kLends = R"(
define internal void @lends() {
entry:
  %ref = alloca %class.ref
  %x = alloca [2 x i32]
  %second = getelementptr [2 x i32], ptr %x, i64 0, i64 1
  call void @make(ptr %ref, ptr %second)
  ret void
}
)";

std::string Said(const Loans &loans) {
  std::vector<std::string> all;
  for (const auto &[function, lenders] : loans.lenders) {
    all.push_back(absl::StrCat(function, " by ", absl::StrJoin(lenders, " ")));
  }
  return absl::StrCat(absl::StrJoin(all, ", "), "; ",
                      absl::StrJoin(loans.assumed, ", "));
}

std::string LentIn(std::string_view program, bool is_whole = true) {
  absl::StatusOr<Module> module = ParseModule(program);
  if (!module.ok()) return absl::StrCat(module.status());
  return Said(LoansIn(*module, is_whole));
}

constexpr std::string_view kLent = "run by lends; lent class.ref";
constexpr std::string_view kNone = "; ";

struct Program {
  std::string_view name;
  std::string_view more;  // after kProgram and kLends
  std::string_view lent;
};

class LentTest : public testing::TestWithParam<Program> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(LentTest, IsWhatRunsOnAVariable) {
  EXPECT_EQ(LentIn(absl::StrCat(kProgram, kLends, GetParam().more)),
            GetParam().lent);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, LentTest,
    testing::Values(
        Program{"One", "", kLent},
        Program{"ByACallerOfTheCaller", R"(
define void @passes(ptr %ref, ptr %x) {
entry:
  call void @make(ptr %ref, ptr %x)
  ret void
}
define internal void @other() {
entry:
  %ref = alloca %class.ref
  %x = alloca i32
  call void @passes(ptr %ref, ptr %x)
  ret void
}
)",
                "run by lends other; callers passes, lent class.ref"},
        Program{"OfACopyThatTheFunctionIsGiven", R"(
define void @copied(ptr %ref, ptr byval(%class.ref) %x) {
entry:
  call void @make(ptr %ref, ptr %x)
  ret void
}
)",
                "run by copied lends; lent class.ref"},
        Program{"ByOneThatCallsItself", R"(
define internal void @again(ptr %ref, ptr %x) {
entry:
  call void @make(ptr %ref, ptr %x)
  call void @again(ptr %ref, ptr %x)
  ret void
}
)",
                kLent},
        Program{"BesideOtherStructs", R"(
%class.pair = type { ptr, ptr }
@there = global i32 0
define void @fills(ptr %ref, ptr %other, ptr %pair) {
entry:
  %x = alloca i32
  %run = getelementptr %class.ref, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  %ptr = getelementptr %class.ref, ptr %ref, i32 0, i32 0
  store ptr %x, ptr %ptr
  %ptr.other = getelementptr %class.ref, ptr %other, i32 0, i32 0
  store ptr @there, ptr %ptr.other
  %own = alloca %class.ref
  %ptr.own = getelementptr %class.ref, ptr %own, i32 0, i32 0
  store ptr @there, ptr %ptr.own
  %first = getelementptr %class.pair, ptr %pair, i32 0, i32 0
  store ptr @there, ptr %first
  store <2 x i64> <i64 1, i64 2>, ptr %pair
  ret void
}
)",
                "run by fills lends; lent class.ref"},
        // It is there when no function runs, or nobody knows until when.
        Program{"NotOfAGlobal", R"(
@there = global i32 0
define void @gives(ptr %ref) {
entry:
  call void @make(ptr %ref, ptr @there)
  ret void
}
)",
                kNone},
        Program{"NotOfWhatIsLoaded", R"(
define void @gives(ptr %ref, ptr %at) {
entry:
  %x = load ptr, ptr %at
  call void @make(ptr %ref, ptr %x)
  ret void
}
)",
                kNone},
        Program{"NotOfWhatAGlobalHas", R"(
@there = global ptr null
define void @gives(ptr %ref) {
entry:
  %x = load ptr, ptr @there
  call void @make(ptr %ref, ptr %x)
  ret void
}
)",
                kNone},
        Program{"NotOfWhatAStructHas", R"(
define void @gives(ptr %ref, ptr %at) {
entry:
  %ptr = getelementptr %class.ref, ptr %at, i32 0, i32 0
  %x = load ptr, ptr %ptr
  call void @make(ptr %ref, ptr %x)
  ret void
}
)",
                kNone},
        Program{"NotOfAVariableWithoutAValue", R"(
define void @gives(ptr %ref) {
entry:
  %at = alloca ptr
  %x = load ptr, ptr %at
  call void @make(ptr %ref, ptr %x)
  ret void
}
)",
                kNone},
        Program{"NotOfAVariableThatHasANumber", R"(
define void @gives(ptr %ref) {
entry:
  %at = alloca ptr
  store i64 0, ptr %at
  %x = load ptr, ptr %at
  call void @make(ptr %ref, ptr %x)
  ret void
}
)",
                kNone},
        Program{"NotOfAVariableThatChanges", R"(
define void @gives(ptr %ref, ptr %other) {
entry:
  %x = alloca i32
  %at = alloca ptr
  store ptr %x, ptr %at
  store ptr %other, ptr %at
  %0 = load ptr, ptr %at
  call void @make(ptr %ref, ptr %0)
  ret void
}
)",
                kNone},
        Program{"NotOfAVariableThatOthersChange", R"(
define void @gives(ptr %ref) {
entry:
  %x = alloca i32
  %at = alloca ptr
  store ptr %x, ptr %at
  call void @outside(ptr %at)
  %0 = load ptr, ptr %at
  call void @make(ptr %ref, ptr %0)
  ret void
}
)",
                kNone},
        Program{"NotIfNobodyKnownCalls", R"(
define void @gives(ptr %ref, ptr %x) {
entry:
  call void @make(ptr %ref, ptr %x)
  ret void
}
)",
                kNone},
        Program{"NotIfAPointerCalls", R"(
@table = global ptr @gives
define void @gives(ptr %ref, ptr %x) {
entry:
  call void @make(ptr %ref, ptr %x)
  ret void
}
define void @calls(ptr %ref) {
entry:
  %x = alloca i32
  call void @gives(ptr %ref, ptr %x)
  ret void
}
)",
                kNone},
        Program{"NotIfItsCallerIsStored", R"(
define void @gives(ptr %ref, ptr %x) {
entry:
  call void @make(ptr %ref, ptr %x)
  ret void
}
define void @calls(ptr %ref, ptr %at) {
entry:
  %x = alloca i32
  call void @gives(ptr %ref, ptr %x)
  store ptr @gives, ptr %at
  ret void
}
)",
                kNone},
        Program{"NotWithTooFewArguments", R"(
define void @calls(ptr %ref) {
entry:
  call void @make(ptr %ref)
  ret void
}
)",
                kNone},
        Program{"NotByACoroutine", R"(
define void @waits(ptr %ref) {
entry:
  %x = alloca i32
  %id = call i32 @llvm.coro.id(i32 16, ptr null, ptr null, ptr null)
  call void @make(ptr %ref, ptr %x)
  ret void
}
)",
                kNone},
        // The address of the function is also somewhere else.
        Program{"NotInATable", "@table = global ptr @run\n", kNone},
        Program{"NotAsAnArgument", R"(
define void @gives() {
entry:
  call void @outside(ptr @run)
  ret void
}
)",
                kNone},
        Program{"NotInAssembly", "module asm \"jmp run\"\n", kNone},
        Program{"NotInAssemblyOfAFunction", R"(
define void @jumps() {
entry:
  call void asm "jmp run", ""()
  ret void
}
)",
                kNone},
        Program{"NotBeforeAllOthers", R"(
@llvm.global_ctors = appending global [1 x { i32, ptr, ptr }] [{ i32, ptr, ptr } { i32 65535, ptr @run, ptr null }]
)",
                kNone},
        Program{"NotWhereNothingNamesIt", R"(
define void @stores(ptr %at) {
entry:
  store ptr @run, ptr %at
  ret void
}
)",
                kNone},
        Program{"NotInAGlobal", R"(
@there = global ptr null
define void @gives() {
entry:
  store ptr @run, ptr @there
  ret void
}
)",
                kNone},
        Program{"NotInAnArray", R"(
define void @gives(ptr %at) {
entry:
  %run = getelementptr [2 x ptr], ptr %at, i64 0, i64 1
  store ptr @run, ptr %run
  ret void
}
)",
                kNone},
        Program{"NotBehindAPointer", R"(
define void @gives(ptr %at) {
entry:
  %run = getelementptr ptr, ptr %at, i64 1
  store ptr @run, ptr %run
  ret void
}
)",
                kNone},
        Program{"NotBehindItsStart", R"(
define void @gives(ptr %at) {
entry:
  store ptr getelementptr (i8, ptr @run, i64 1), ptr %at
  ret void
}
)",
                kNone},
        Program{"NotBehindTheFirst", R"(
define void @stores(ptr %at) {
entry:
  %run = getelementptr %class.ref, ptr %at, i32 1, i32 1
  store ptr @run, ptr %run
  ret void
}
)",
                kNone},
        Program{"NotInAStructFromElsewhere", R"(
define void @stores(ptr %at) {
entry:
  %x = alloca i32
  %ref = load ptr, ptr %at
  %run = getelementptr %class.ref, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  %ptr = getelementptr %class.ref, ptr %ref, i32 0, i32 0
  store ptr %x, ptr %ptr
  ret void
}
)",
                kNone},
        Program{"NotAlone", R"(
define void @stores(ptr %ref) {
entry:
  %run = getelementptr %class.ref, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  ret void
}
)",
                kNone},
        // What was there before is beside it if the two are not stored
        // together.
        Program{"NotWhereTheOtherIsNotStored", R"(
define internal void @fills(ptr %ref, i1 %c) {
entry:
  %x = alloca i32
  br i1 %c, label %first, label %second
first:
  %ptr = getelementptr %class.ref, ptr %ref, i32 0, i32 0
  store ptr %x, ptr %ptr
  ret void
second:
  %run = getelementptr %class.ref, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  ret void
}
)",
                kNone},
        Program{"NotIfAnotherHasItBetween", R"(
define internal void @fills(ptr %ref) {
entry:
  %x = alloca i32
  %run = getelementptr %class.ref, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  call void @run(ptr %ref)
  %ptr = getelementptr %class.ref, ptr %ref, i32 0, i32 0
  store ptr %x, ptr %ptr
  ret void
}
)",
                kNone},
        // Who kept the address of the struct may call through it.
        Program{"NotIfOthersMayRunBetween", R"(
define void @asks() {
entry:
  call void @outside(ptr null)
  ret void
}
define internal void @fills(ptr %ref) {
entry:
  %x = alloca i32
  %run = getelementptr %class.ref, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  call void @asks()
  %ptr = getelementptr %class.ref, ptr %ref, i32 0, i32 0
  store ptr %x, ptr %ptr
  ret void
}
)",
                kNone},
        Program{"NotIfAVariableIsCalledBetween", R"(
@there = global i32 0
define internal void @fills(ptr %ref) {
entry:
  %x = alloca i32
  %run = getelementptr %class.ref, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  call void @there()
  %ptr = getelementptr %class.ref, ptr %ref, i32 0, i32 0
  store ptr %x, ptr %ptr
  ret void
}
)",
                kNone},
        Program{"NotIfAPointerIsCalledBetween", R"(
define internal void @fills(ptr %ref, ptr %kept) {
entry:
  %x = alloca i32
  %ptr = getelementptr %class.ref, ptr %ref, i32 0, i32 0
  store ptr %x, ptr %ptr
  call void %kept()
  %run = getelementptr %class.ref, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  ret void
}
)",
                kNone},
        // A register may have the name of a function that was seen before.
        Program{"NotIfAPointerWithTheNameOfAFunctionIsCalledBetween", R"(
define void @counts(ptr %counts) {
entry:
  call void %counts()
  ret void
}
define internal void @fills(ptr %ref, ptr %kept) {
entry:
  %x = alloca i32
  %ptr = getelementptr %class.ref, ptr %ref, i32 0, i32 0
  store ptr %x, ptr %ptr
  call void @counts(ptr %kept)
  %run = getelementptr %class.ref, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  ret void
}
)",
                kNone},
        Program{"OverACallThatStaysInside", R"(
define void @counts(i32 %n) {
entry:
  call void @llvm.lifetime.start.p0(ptr null)
  call void @counts(i32 1)
  ret void
}
define internal void @fills(ptr %ref) {
entry:
  %x = alloca i32
  %run = getelementptr %class.ref, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  call void @counts(i32 0)
  %ptr = getelementptr %class.ref, ptr %ref, i32 0, i32 0
  store ptr %x, ptr %ptr
  ret void
}
)",
                "run by fills lends; lent class.ref"},
        Program{"NotBesideANumber", R"(
define void @stores(ptr %ref) {
entry:
  %run = getelementptr %class.ref, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  %number = getelementptr %class.ref, ptr %ref, i32 0, i32 2
  store i64 1, ptr %number
  ret void
}
)",
                kNone},
        Program{"NotBesideTwo", R"(
define void @stores(ptr %ref) {
entry:
  %x = alloca i32
  %run = getelementptr %class.ref, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  %ptr = getelementptr %class.ref, ptr %ref, i32 0, i32 0
  store ptr %x, ptr %ptr
  store ptr null, ptr %ptr
  ret void
}
)",
                kNone},
        Program{"NotOverAnother", R"(
define void @stores(ptr %ref, ptr %other) {
entry:
  %run = getelementptr %class.ref, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  store ptr %other, ptr %run
  ret void
}
)",
                kNone},
        Program{"NotBesideThatOfAnotherStruct", R"(
define void @stores(ptr %both) {
entry:
  %x = alloca i32
  %a = getelementptr %class.two, ptr %both, i32 0, i32 0
  %b = getelementptr %class.two, ptr %both, i32 0, i32 1
  %run = getelementptr %class.ref, ptr %a, i32 0, i32 1
  store ptr @run, ptr %run
  %ptr = getelementptr %class.ref, ptr %b, i32 0, i32 0
  store ptr %x, ptr %ptr
  ret void
}
)",
                kNone},
        Program{"NotInAStructWithoutAName", R"(
define void @stores(ptr %ref) {
entry:
  %x = alloca i32
  %run = getelementptr { ptr, ptr }, ptr %ref, i32 0, i32 1
  store ptr @run, ptr %run
  %ptr = getelementptr { ptr, ptr }, ptr %ref, i32 0, i32 0
  store ptr %x, ptr %ptr
  ret void
}
)",
                kNone},
        Program{"NotWhereARegisterIsMadeFromItself", R"(
define void @stores(ptr %ref) {
entry:
  ret void
never:
  %x = getelementptr i8, ptr %x, i64 1
  call void @make(ptr %ref, ptr %x)
  ret void
}
)",
                kNone}),
    [](const testing::TestParamInfo<Program> &program) {
      return std::string(program.param.name);
    });

TEST(LentInPartTest, NothingIsKnown) {
  EXPECT_EQ(LentIn(absl::StrCat(kProgram, kLends)), kLent);
  EXPECT_EQ(LentIn(absl::StrCat(kProgram, kLends), /*is_whole=*/false), kNone);
  constexpr std::string_view kUnread =
      "define void @odd() {\nentry:\n  what\n}\n"
      "define void @f() {\nentry:\n  call void @odd()\n  call void @lends()\n"
      "  ret void\n}\n";
  std::vector<std::string> entries = {"f"};
  ASSERT_OK_AND_ASSIGN(
      Module module,
      ParseWhatIsKnown(absl::StrCat(kProgram, kLends, kUnread), entries));
  EXPECT_EQ(Said(LoansIn(module, /*is_whole=*/true)), kNone);
}

TEST(LentWeakTest, RestsOnNoOtherDefinition) {
  ASSERT_OK_AND_ASSIGN(Module module,
                       ParseProgram("define weak void @hook() {\nentry:\n"
                                    "  ret void\n}\n"));
  EXPECT_THAT(LoansIn(module, /*is_whole=*/true).assumed,
              ElementsAre("weak hook"));
}

// What clang makes of Abseil's.
TEST(LentLambdaTest, IsThatOfAFunctionRef) {
  ASSERT_OK_AND_ASSIGN(std::string text,
                       ReadFileToString("bedrock/equivalence/lent_text.ll"));
  ASSERT_OK_AND_ASSIGN(Module module, ParseModule(text));
  Loans loans = LoansIn(module, /*is_whole=*/true);
  ASSERT_EQ(loans.lenders.size(), 1);
  EXPECT_THAT(loans.lenders.begin()->first, HasSubstr("InvokeObject"));
  EXPECT_THAT(loans.lenders.begin()->second, ElementsAre("Lends"));
  EXPECT_THAT(loans.assumed, ElementsAre(EndsWith("::FunctionRef")));
}

}  // namespace
}  // namespace bedrock
