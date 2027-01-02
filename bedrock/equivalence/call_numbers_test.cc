// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What is known of each bit that a call of a function gives back.
//
// No proof was tried of what reads a program, for the reason in ir_test.cc, and
// one of terms cannot be had, as term_test.cc says. known_bits_test.cc proves
// what needs neither.
#include "bedrock/equivalence/call_numbers.h"

#include <cstdint>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/strings/str_cat.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/known_bits.h"
#include "bedrock/equivalence/term.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

// source: an address and C's long on x86-64.
constexpr int kLong = 64;
// chosen: a number whose bits are not all the same.
constexpr uint64_t kFive = 5;

constexpr std::string_view kProgram = R"(
%struct.s = type { i32, [6 x i16], i64 }
@one = global %struct.s zeroinitializer
@var = global i64 0
declare i64 @llvm.expect.i64(i64, i64)
declare i64 @outside(i64)
declare void @llvm.lifetime.start.p0(ptr)
declare void @llvm.lifetime.end.p0(ptr)
define i64 @f(i64 %five, ptr %p, i1 %c, i64 %n) {
entry:
  %var = alloca i64
  %old = load i64, ptr %p
)";

// The bits of what @f gives back in hexadecimal digits: which are 1, which are
// 0, and which are those of %old. %five is 5, and of the others nothing is
// known.
struct Case {
  std::string_view body;
  std::string_view bits;
};
void PrintTo(const Case &each, std::ostream *absl_nonnull out) {
  *out << each.body;
}

class CallNumbersTest : public testing::TestWithParam<Case> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(CallNumbersTest, HaveKnownBits) {
  ASSERT_OK_AND_ASSIGN(Module module, ParseModule(absl::StrCat(
                                          kProgram, GetParam().body, "\n}\n")));
  const Function &function = module.functions.at("f");
  Terms terms;
  std::vector<TermRef> arguments = {
      terms.Constant(kLong, kFive), terms.Symbol(kLong, "p"),
      terms.Symbol(1, "c"), terms.Symbol(kLong, "n")};
  CallNumbers numbers(function, arguments, terms);
  Value old = {
      .kind = Value::Kind::kRegister, .type = function.result, .name = "old"};
  const Instruction &last = function.blocks.back().instructions.back();
  KnownBits bits = KnownBitsOf(numbers.Of(last.operands[0]), numbers.Of(old));
  EXPECT_EQ(absl::StrCat("1:", absl::Hex(bits.ones), " 0:",
                         absl::Hex(bits.zeros), " old:", absl::Hex(bits.kept)),
            GetParam().bits);
}

constexpr std::string_view kNothing = "1:0 0:0 old:0";

// What is made of the old number.
// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    OfTheOld, CallNumbersTest,
    testing::Values(
        Case{"ret i64 %old", "1:0 0:0 old:ffffffffffffffff"},
        // As clang sets a bit-field.
        Case{R"(  %r = and i64 %old, -13
  %r1 = or i64 %r, 4
  ret i64 %r1)",
             "1:4 0:8 old:fffffffffffffff3"},
        Case{R"(  %r = xor i64 %old, 1
  ret i64 %r)",
             "1:0 0:0 old:fffffffffffffffe"},
        Case{R"(  %r = trunc i64 %old to i8
  %r1 = zext i8 %r to i64
  ret i64 %r1)",
             "1:0 0:ffffffffffffff00 old:ff"},
        Case{R"(  %r = lshr i64 %old, 8
  ret i64 %r)",
             "1:0 0:ff00000000000000 old:0"},
        Case{R"(  %r = lshr i64 %old, 8
  %r1 = shl i64 %r, 8
  ret i64 %r1)",
             "1:0 0:ff old:ffffffffffffff00"},
        Case{R"(  %r = or i64 %old, 4
  %r1 = or i64 %old, 6
  %r2 = select i1 %c, i64 %r, i64 %r1
  ret i64 %r2)",
             "1:4 0:0 old:fffffffffffffff9"},
        // One half of it, and another number beside that.
        Case{R"(  %r = trunc i64 %old to i32
  %r1 = zext i32 %r to i64
  %r2 = trunc i64 %n to i32
  %r3 = zext i32 %r2 to i64
  %r4 = shl i64 %r3, 32
  %r5 = or i64 %r1, %r4
  ret i64 %r5)",
             "1:0 0:0 old:ffffffff"},
        // None of its bits is where it was, or it is not known where.
        Case{R"(  %r = add i64 %old, 1
  ret i64 %r)",
             kNothing},
        Case{R"(  %r = mul i64 %old, 3
  ret i64 %r)",
             kNothing},
        Case{R"(  %r = add i64 %old, %n
  ret i64 %r)",
             kNothing},
        Case{R"(  %r = lshr i64 %old, %n
  ret i64 %r)",
             kNothing},
        Case{R"(  %r = lshr i64 %old, 64
  ret i64 %r)",
             kNothing},
        Case{R"(  %r = load i128, ptr %p
  %r1 = trunc i128 %r to i64
  ret i64 %r1)",
             kNothing}));

// What is calculated from constants.
// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    OfConstants, CallNumbersTest,
    testing::Values(
        // As set_bit and clear_bit of Linux make a byte.
        Case{R"(  %r = and i64 %five, 7
  %r1 = trunc i64 %r to i32
  %r2 = shl i32 1, %r1
  %r3 = xor i32 %r2, -1
  %r4 = zext i32 %r3 to i64
  ret i64 %r4)",
             "1:ffffffdf 0:ffffffff00000020 old:0"},
        Case{R"(  %r = sub i64 %five, 8
  %r1 = mul i64 %r, 7
  %r2 = sdiv i64 %r1, 2
  %r3 = srem i64 %r2, 7
  ret i64 %r3)",
             "1:fffffffffffffffd 0:2 old:0"},
        Case{R"(  %r = udiv i64 %five, 2
  %r1 = urem i64 %five, 3
  %r2 = shl i64 %r1, 4
  %r3 = or i64 %r, %r2
  ret i64 %r3)",
             "1:22 0:ffffffffffffffdd old:0"},
        Case{R"(  %r = trunc i64 %five to i8
  %r1 = sub i8 %r, 9
  %r2 = ashr i8 %r1, 1
  %r3 = sext i8 %r2 to i64
  ret i64 %r3)",
             "1:fffffffffffffffe 0:1 old:0"},
        Case{R"(  %r = call i64 @llvm.expect.i64(i64 %five, i64 0)
  %r1 = freeze i64 %r
  ret i64 %r1)",
             "1:5 0:fffffffffffffffa old:0"},
        Case{R"(  %r = inttoptr i64 %five to ptr
  %r1 = ptrtoint ptr %r to i64
  ret i64 %r1)",
             "1:5 0:fffffffffffffffa old:0"},
        // How far an address is from another.
        Case{R"(  %r = getelementptr %struct.s, ptr %p, i32 0, i32 1, i64 %five
  %r1 = ptrtoint ptr %r to i64
  %r2 = ptrtoint ptr %p to i64
  %r3 = sub i64 %r1, %r2
  ret i64 %r3)",
             "1:e 0:fffffffffffffff1 old:0"},
        Case{
            R"(  %r = getelementptr i32, ptr getelementptr (i8, ptr @one, i64 9), i32 -1
  %r1 = ptrtoint ptr %r to i64
  %r2 = ptrtoint ptr @one to i64
  %r3 = sub i64 %r1, %r2
  ret i64 %r3)",
            "1:5 0:fffffffffffffffa old:0"}));

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    OfVariables, CallNumbersTest,
    testing::Values(Case{R"(  store i64 %old, ptr %var
  %r = load i64, ptr %var
  ret i64 %r)",
                         "1:0 0:0 old:ffffffffffffffff"},
                    // As clang says where its scope is.
                    Case{R"(  call void @llvm.lifetime.start.p0(ptr %var)
  store i64 %old, ptr %var
  %r = load i64, ptr %var
  call void @llvm.lifetime.end.p0(ptr %var)
  ret i64 %r)",
                         "1:0 0:0 old:ffffffffffffffff"},
                    // Stored later, maybe more than once.
                    Case{R"(  br label %next
next:
  store i64 %five, ptr %var
  %r = load i64, ptr %var
  ret i64 %r)",
                         "1:5 0:fffffffffffffffa old:0"},
                    Case{R"(  br label %next
next:
  store i64 %old, ptr %var
  %r = load i64, ptr %var
  ret i64 %r)",
                         kNothing},
                    Case{R"(  br label %next
next:
  %r = load i64, ptr %var
  %r1 = add i64 %r, 1
  store i64 %r1, ptr %var
  ret i64 %r1)",
                         kNothing},
                    // What is in it is not known.
                    Case{R"(  store i64 1, ptr %var
  store i64 1, ptr %var
  %r = load i64, ptr %var
  ret i64 %r)",
                         kNothing},
                    Case{R"(  store i64 1, ptr %var
  store ptr %var, ptr %p
  %r = load i64, ptr %var
  ret i64 %r)",
                         kNothing},
                    Case{R"(  store i64 1, ptr %var
  %r = insertvalue { ptr, i64 } { ptr null, i64 1 }, ptr %var, 0
  %r1 = load i64, ptr %var
  ret i64 %r1)",
                         kNothing},
                    Case{R"(  store i32 1, ptr %var
  %r = load i64, ptr %var
  ret i64 %r)",
                         kNothing},
                    Case{R"(  %r = load i64, ptr %var
  ret i64 %r)",
                         kNothing},
                    // A variable of the program with the same name is another.
                    Case{R"(  store i64 1, ptr @var
  %r = load i64, ptr %var
  ret i64 %r)",
                         kNothing},
                    Case{R"(  store i64 1, ptr %var
  %r = load i64, ptr @var
  ret i64 %r)",
                         kNothing}));

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    OfWhatIsNotKnown, CallNumbersTest,
    testing::Values(Case{"ret i64 undef", kNothing},
                    Case{R"(  %r = call i64 @outside(i64 %five)
  ret i64 %r)",
                         kNothing},
                    Case{R"(  %r = bitcast double 1.000000e+00 to i64
  ret i64 %r)",
                         kNothing},
                    Case{R"(  %r = atomicrmw or ptr %p, i64 %five seq_cst
  ret i64 %r)",
                         kNothing}));

}  // namespace
}  // namespace bedrock
