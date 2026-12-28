// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What LLVM's language has and clang seldom makes of C, on small programs in
// that language: what may be undefined, and what the tool does not know.
//
// No proof was tried, for the reasons in equivalence_test.cc.
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Contains;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;

constexpr std::string_view kAround = R"(
%struct.a = type { i32, i32 }
%struct.other = type { i32, i32 }
%struct.b = type { i32, %struct.a, [2 x i32] }
%struct.c = type { ptr, i64 }
%struct.many = type { [3 x %struct.a] }
%struct.zero = type { [0 x i32] }
%struct.gap = type { i8, i32 }
%struct.bytes = type { i8, i8, i8, i8, i8, i8, i8, i8, i8 }
!8 = !{i64 8}
@table = constant [2 x i32] [i32 1, i32 2]
@mixed = constant { i32, ptr } { i32 3, ptr @table }
@places = constant [2 x ptr] [ptr @table, ptr @take]
declare void @llvm.memset.p0.i64(ptr, i8, i64, i1)
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
declare void @llvm.trap()
declare void @take(ptr)
declare i32 @undefined()
define i32 @inner(i32 %x) {
entry:
  ret i32 %x
}
define void @nothing(i32 %x) {
entry:
  ret void
}
define i32 @holds(i32 %a) {
entry:
  ret i32 1
}
define i32 @no_address(ptr %c) {
entry:
  %d = icmp ne ptr %c, null
  %e = zext i1 %d to i32
  ret i32 %e
}
define i32 @is_any(ptr %c) {
entry:
  ret i32 1
}
define i32 @is_seven(i32 %x) {
entry:
  %d = icmp eq i32 %x, 7
  %e = zext i1 %d to i32
  ret i32 %e
}
define i32 @clears(ptr %p) {
entry:
  call void @llvm.memset.p0.i64(ptr %p, i8 0, i64 8, i1 false)
  %c = getelementptr %struct.a, ptr %p, i64 0, i32 1
  %d = load i32, ptr %c
  %e = icmp eq i32 %d, 0
  %g = zext i1 %e to i32
  ret i32 %g
}
define i32 @writes(ptr %p) {
entry:
  %c = getelementptr inbounds %struct.a, ptr %p, i64 0, i32 1
  store i32 9, ptr %c
  call void @llvm.memset.p0.i64(ptr %p, i8 0, i64 4, i1 false)
  %d = load i32, ptr %c
  %e = icmp eq i32 %d, 9
  %g = zext i1 %e to i32
  ret i32 %g
}
)";

// A program whose function `f` has `body`.
std::string With(std::string_view body) {
  return absl::StrCat(kAround,
                      "define i32 @f(i32 %a, i32 %b, i64 %w, ptr %p, ptr %q) "
                      "{\nentry:\n  ",
                      body, "\n}\n");
}

// The failures of f, none if both do the same.
absl::StatusOr<std::vector<std::string>> Failures(
    std::string_view before, std::string_view now,
    std::string_view lines_of_spec = "") {
  ASSIGN_OR_RETURN(Module old_module, ParseModule(With(before)));
  ASSIGN_OR_RETURN(Module new_module, ParseModule(With(now)));
  ASSIGN_OR_RETURN(Spec spec, ParseSpec(lines_of_spec));
  Solver solver(Z3_PATH);
  ASSIGN_OR_RETURN(Report report, Compare(old_module, new_module, spec, solver,
                                          {.only = "f"}));
  return report.functions.at(0).failures;
}

// ParseModule takes this phi, which clang never makes: no answer is right.
TEST(MachineTest, APhiInTheMiddleOfABlockIsAnError) {
  constexpr std::string_view kMiddle =
      "br label %end\nend:\n"
      "  %y = add i32 1, 0\n"
      "  %c = phi i32 [ 5, %entry ]\n"
      "  ret i32 %c";
  absl::Status status = Failures("ret i32 5", kMiddle).status();
  EXPECT_THAT(absl::StrCat(status), HasSubstr("out of its place"));
}

struct Flagged {
  std::string_view with;
  std::string_view without;
};

class FlagTest : public testing::TestWithParam<Flagged> {};

// `with` is undefined for some numbers for which `without` is not.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(FlagTest, OnlyTheOldVersionMayBeUndefinedOnItsOwn) {
  auto [with, without] = GetParam();
  auto body = [](std::string_view instruction) {
    return absl::StrCat("%c = ", instruction, "\n  ret i32 %c");
  };
  ASSERT_OK_AND_ASSIGN(auto both, Failures(body(with), body(with)));
  EXPECT_THAT(both, IsEmpty());
  ASSERT_OK_AND_ASSIGN(auto old, Failures(body(with), body(without)));
  EXPECT_THAT(old, IsEmpty());
  ASSERT_OK_AND_ASSIGN(auto now, Failures(body(without), body(with)));
  EXPECT_THAT(now, Contains(HasSubstr("may do what is not defined")));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Machine, FlagTest,
    testing::Values(
        Flagged{"add nuw i32 %a, %b", "add i32 %a, %b"},
        Flagged{"add nsw i32 %a, %b", "add i32 %a, %b"},
        Flagged{"sub nuw i32 %a, %b", "sub i32 %a, %b"},
        Flagged{"sub nsw i32 %a, %b", "sub i32 %a, %b"},
        Flagged{"mul nuw i32 %a, %b", "mul i32 %a, %b"},
        Flagged{"mul nsw i32 %a, %b", "mul i32 %a, %b"},
        Flagged{"shl nuw i32 %a, 3", "shl i32 %a, 3"},
        Flagged{"shl nsw i32 %a, 3", "shl i32 %a, 3"},
        Flagged{"lshr exact i32 %a, 3", "lshr i32 %a, 3"},
        Flagged{"udiv exact i32 %a, 3", "udiv i32 %a, 3"},
        Flagged{"sdiv exact i32 %a, 3", "sdiv i32 %a, 3"},
        Flagged{"or disjoint i32 %a, %b", "or i32 %a, %b"},
        Flagged{"load i32, ptr %p, align 4", "load i32, ptr %p, align 1"},
        Flagged{"load i32, ptr %p, align 2", "load i32, ptr %p, align 1"},
        Flagged{"load i32, ptr %p, align 16", "load i32, ptr %p, align 8"},
        Flagged{"load i32, ptr %p, align 8", "load i32, ptr %p, align 4"},
        Flagged{"trunc nuw i64 %w to i32", "trunc i64 %w to i32"},
        Flagged{"trunc nsw i64 %w to i32", "trunc i64 %w to i32"}));

struct Pair {
  std::string_view before;
  std::string_view now;
};

class PromiseTest : public testing::TestWithParam<Pair> {};

// What the old version is undefined for says nothing of other numbers, for
// which the new one is.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PromiseTest, OnePromiseIsNotAnother) {
  auto [before, now] = GetParam();
  ASSERT_OK_AND_ASSIGN(auto same, Failures(now, now));
  EXPECT_THAT(same, IsEmpty());
  ASSERT_OK_AND_ASSIGN(auto failures, Failures(before, now));
  EXPECT_THAT(failures, Contains(HasSubstr("may do what is not defined")));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Machine, PromiseTest,
    testing::Values(
        Pair{"%c = mul nsw i32 %a, %b\n  ret i32 %c",
             "%c = mul nuw i32 %a, %b\n  ret i32 %c"},
        Pair{"%c = mul nuw i32 %a, %b\n  ret i32 %c",
             "%c = mul nsw i32 %a, %b\n  ret i32 %c"},
        Pair{"%c = mul nsw i64 %w, 3\n  store i64 %c, ptr %p\n  ret i32 1",
             "%c = mul nuw i64 %w, 3\n  store i64 %c, ptr %p\n  ret i32 1"},
        Pair{"%c = shl nsw i32 %a, 3\n  ret i32 %c",
             "%c = shl nuw i32 %a, 3\n  ret i32 %c"},
        Pair{"%c = shl nuw i32 %a, 3\n  ret i32 %c",
             "%c = shl nsw i32 %a, 3\n  ret i32 %c"},
        Pair{"%c = trunc nsw i64 %w to i32\n  ret i32 %c",
             "%c = trunc nuw i64 %w to i32\n  ret i32 %c"},
        Pair{"%c = trunc nuw i64 %w to i32\n  ret i32 %c",
             "%c = trunc nsw i64 %w to i32\n  ret i32 %c"},
        Pair{"%c = load ptr, ptr %p\n  ret i32 1",
             "%c = load ptr, ptr %p, !nonnull !8\n  ret i32 1"},
        Pair{"%c = load ptr, ptr %p\n  ret i32 1",
             "%c = load ptr, ptr %p, !align !8\n  ret i32 1"},
        // An index that is less than 0.
        Pair{"%c = getelementptr inbounds i32, ptr %p, i64 %w\n"
             "  %d = load i32, ptr %c\n  ret i32 %d",
             "%c = getelementptr inbounds nuw i32, ptr %p, i64 %w\n"
             "  %d = load i32, ptr %c\n  ret i32 %d"},
        // One that is so large that its product with 4 is the same.
        Pair{"%c = getelementptr inbounds i32, ptr %p, i64 %w\n"
             "  %d = load i32, ptr %c\n  ret i32 %d",
             "%x = xor i64 %w, 4611686018427387904\n"
             "  %c = getelementptr inbounds i32, ptr %p, i64 %x\n"
             "  %d = load i32, ptr %c\n  ret i32 %d"}));

class EndTest : public testing::TestWithParam<Pair> {};

// `now` passes the end of a variable or a table, which `before` does not. What
// is past the end is never read, so only the end tells them apart.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(EndTest, OnlyTheOldVersionMayPassIt) {
  auto body = [](std::string_view instructions) {
    return absl::StrCat("%x = alloca [2 x i32]\n  ", instructions,
                        "\n  ret i32 1");
  };
  auto [before, now] = GetParam();
  ASSERT_OK_AND_ASSIGN(auto same, Failures(body(now), body(now)));
  EXPECT_THAT(same, IsEmpty());
  ASSERT_OK_AND_ASSIGN(auto passes, Failures(body(before), body(now)));
  EXPECT_THAT(passes, Contains(HasSubstr("may do what is not defined")));
}

// A variable that is smaller than it was.
TEST(MachineTest, TheEndIsThatOfTheNewVersion) {
  constexpr std::string_view kCopies =
      "call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %x, i64 %w, i1 false)";
  for (std::string_view uses :
       {std::string_view("%c = getelementptr inbounds i8, ptr %x, i64 %w"),
        std::string_view(
            "%c = getelementptr i8, ptr %x, i64 %w\n  store i8 1, ptr %c"),
        std::string_view(
            "%c = getelementptr i8, ptr %x, i64 %w\n  %d = load i8, ptr %c"),
        std::string_view(
            "call void @llvm.memset.p0.i64(ptr %x, i8 0, i64 %w, i1 false)"),
        kCopies}) {
    SCOPED_TRACE(uses);
    auto body = [&](std::string_view size) {
      return absl::StrCat("%x = alloca [", size, " x i8]\n  ", uses,
                          "\n  ret i32 1");
    };
    ASSERT_OK_AND_ASSIGN(auto grows, Failures(body("8"), body("16")));
    EXPECT_THAT(grows, Not(Contains(HasSubstr("may do what is not defined"))));
    ASSERT_OK_AND_ASSIGN(auto shrinks, Failures(body("16"), body("8")));
    EXPECT_THAT(shrinks, Contains(HasSubstr("may do what is not defined")));
  }
}

// Only what nobody set may be anything, not what has such a name.
TEST(MachineTest, ANameSaysNothingOfTheValue) {
  for (std::string_view value :
       {"%undefined = call i32 @undefined()\n  ret i32 %undefined",
        "%undefined.addr = alloca i32\n  store i32 %a, ptr %undefined.addr\n"
        "  br label %undefined\nundefined:\n"
        "  %c = load i32, ptr %undefined.addr\n  ret i32 %c"}) {
    SCOPED_TRACE(value);
    std::string wrong(value);
    wrong.replace(wrong.rfind("ret i32 "), std::string::npos, "ret i32 5");
    ASSERT_OK_AND_ASSIGN(auto same, Failures(value, value));
    EXPECT_THAT(same, IsEmpty());
    ASSERT_OK_AND_ASSIGN(auto failures, Failures(value, wrong));
    EXPECT_THAT(failures, Not(IsEmpty()));
  }
}

constexpr std::string_view kClear =
    "call void @llvm.memset.p0.i64(ptr %x, i8 0, i64 8, i1 false)\n  ";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Machine, EndTest,
    testing::Values(
        Pair{"%c = load i64, ptr %x",
             "%c = getelementptr i8, ptr %x, i64 4\n  %d = load i64, ptr %c"},
        Pair{kClear,
             "call void @llvm.memset.p0.i64(ptr %x, i8 0, i64 9, i1 false)"},
        Pair{kClear,
             "call void @llvm.memset.p0.i64(ptr %x, i8 0, i64 %w, i1 false)"},
        Pair{kClear,
             "%c = getelementptr i8, ptr %x, i64 1\n"
             "  call void @llvm.memset.p0.i64(ptr %c, i8 0, i64 8, i1 false)"},
        Pair{"call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %x, i64 8, "
             "i1 false)",
             "call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %x, i64 9, "
             "i1 false)"},
        Pair{"call void @llvm.memcpy.p0.p0.i64(ptr %x, ptr %p, i64 8, "
             "i1 false)",
             "call void @llvm.memcpy.p0.p0.i64(ptr %x, ptr %p, i64 9, "
             "i1 false)"},
        Pair{"%y = alloca i64\n"
             "  call void @llvm.memcpy.p0.p0.i64(ptr %y, ptr %x, i64 8, "
             "i1 false)",
             "%y = alloca [9 x i8]\n"
             "  call void @llvm.memcpy.p0.p0.i64(ptr %y, ptr %x, i64 9, "
             "i1 false)"},
        Pair{"call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr @table, i64 8, "
             "i1 false)",
             "call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr @table, i64 9, "
             "i1 false)"}));

class SameTest : public testing::TestWithParam<Pair> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(SameTest, IsProven) {
  ASSERT_OK_AND_ASSIGN(auto failures,
                       Failures(GetParam().before, GetParam().now));
  EXPECT_THAT(failures, IsEmpty());
}

struct Itself {
  std::string_view body;
  std::string_view spec = {};
};

class ItselfTest : public testing::TestWithParam<Itself> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(ItselfTest, IsTheSame) {
  auto [body, spec] = GetParam();
  ASSERT_OK_AND_ASSIGN(auto failures, Failures(body, body, spec));
  EXPECT_THAT(failures, IsEmpty());
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Machine, ItselfTest,
    testing::Values(
        // What is called was read in a block before.
        Itself{"%c = load ptr, ptr %p\n  %z = icmp eq i32 %a, 0\n"
               "  br i1 %z, label %one, label %two\n"
               "one:\n  br label %two\n"
               "two:\n  %d = call i32 %c()\n  ret i32 %d"},
        // It was made of another address, or of two.
        Itself{"%c = getelementptr i8, ptr %p, i64 0\n"
               "  %d = call i32 %c()\n  ret i32 %d"},
        Itself{"%c = getelementptr i8, ptr %p, i64 8\n"
               "  %d = load ptr, ptr %c\n  %e = call i32 %d()\n  ret i32 %e"},
        // The address of a constant is the same at each place.
        Itself{"%c = getelementptr i8, ptr @table, i64 0\n"
               "  %d = getelementptr i8, ptr @table, i64 4\n"
               "  %z = icmp eq i32 %a, 0\n"
               "  br i1 %z, label %one, label %two\n"
               "one:\n  br label %two\n"
               "two:\n  %e = load i32, ptr %c\n  %g = load i32, ptr %d\n"
               "  %h = add i32 %e, %g\n  ret i32 %h"},
        Itself{"%c = getelementptr inbounds { i32, i32 }, ptr %p, i64 0, "
               "i32 1\n  %d = load i32, ptr %c\n  ret i32 %d"},
        Itself{"%c = getelementptr inbounds %struct.a, ptr %p, i64 %w, i32 1\n"
               "  %d = load i32, ptr %c\n  ret i32 %d"},
        Itself{"%c = getelementptr inbounds %struct.a, ptr %p, i64 1, i32 1\n"
               "  %d = load i32, ptr %c\n  ret i32 %d"},
        Itself{"%c = load i32, ptr @mixed\n  ret i32 %c"},
        Itself{"%c = getelementptr inbounds [0 x i32], ptr %p, i64 0, i64 1\n"
               "  %d = load i32, ptr %c\n  ret i32 %d"},
        // Past the end of a table, which the old version did not do.
        Itself{"%c = getelementptr i8, ptr @table, i64 6\n"
               "  %d = load i32, ptr %c\n  ret i32 %d"},
        Itself{"%c = getelementptr %struct.b, ptr %p, i64 1\n"
               "  call void @llvm.memcpy.p0.p0.i64(ptr %c, ptr %q, i64 20, i1 "
               "false)\n  ret i32 1"},
        Itself{"%c = getelementptr %struct.bytes, ptr %p, i64 1\n"
               "  call void @llvm.memcpy.p0.p0.i64(ptr %c, ptr %q, i64 9, i1 "
               "false)\n  ret i32 1"},
        Itself{"%x = alloca %struct.other\n  %y = alloca %struct.other\n"
               "  call void @llvm.memcpy.p0.p0.i64(ptr %x, ptr %y, i64 8, i1 "
               "false)\n"
               "  call void @llvm.memcpy.p0.p0.i64(ptr %x, ptr @table, i64 8, "
               "i1 false)\n  ret i32 1",
               "field struct.a 1"},
        Itself{"call void @llvm.memset.p0.i64(ptr %p, i8 0, i64 24, i1 false)\n"
               "  ret i32 1",
               "field struct.a 1"},
        Itself{"%c = add nsw i32 %a, %b\n  %d = call i32 @undefined()\n"
               "  %e = add nsw i32 %a, %b\n  ret i32 %e"},
        // A range of what is written, and of what is not.
        Itself{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
               "  %d = getelementptr %struct.a, ptr %q, i64 0, i32 1\n"
               "  store i32 3, ptr %d\n  %e = load i32, ptr %c\n"
               "  store i32 2, ptr %c\n  %g = load i32, ptr %c\n"
               "  %h = add i32 %e, %g\n  ret i32 %h",
               "field struct.a 1 range 0 5"},
        Itself{"%c = getelementptr %struct.c, ptr %p, i64 0, i32 0\n"
               "  %d = getelementptr %struct.c, ptr %q, i64 0, i32 0\n"
               "  store ptr null, ptr %d\n  %e = load ptr, ptr %c\n"
               "  store ptr null, ptr %c\n  %g = load ptr, ptr %c\n"
               "  store ptr %e, ptr %q\n  ret i32 1",
               "field struct.c 0 extent 8"},
        // What a predicate writes is gone after it.
        Itself{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
               "  store i32 3, ptr %c\n  ret i32 1",
               "field struct.a 1 range 0 5\nrequires f writes"},
        Itself{"ret i32 1", "field struct.a 1\nrequires f clears"},
        Itself{"%c = call i32 @inner(i32 %a)\n  call i32 @inner(i32 %b)\n"
               "  call void @nothing(i32 %a)\n  ret i32 %c",
               "inline inner\ninline nothing"},
        // A predicate of an address that is no variable's.
        Itself{"%c = getelementptr i8, ptr %p, i64 0\n"
               "  %z = icmp eq ptr %c, null\n"
               "  br i1 %z, label %none, label %some\n"
               "none:\n  ret i32 1\n"
               "some:\n  %d = getelementptr i8, ptr %c, i64 0\n"
               "  %y = icmp eq i32 %a, 0\n"
               "  br i1 %y, label %one, label %two\n"
               "one:\n  br label %two\n"
               "two:\n  store i32 1, ptr %c\n  ret i32 1",
               "holds f no_address two"},
        Itself{"%x = alloca i32\n  store ptr %x, ptr %p\n  ret i32 1"},
        // A struct with something between its members, to a variable from the
        // memory, a variable and a table.
        Itself{"%x = alloca %struct.gap\n  %y = alloca %struct.gap\n"
               "  call void @llvm.memcpy.p0.p0.i64(ptr %x, ptr %p, i64 8, i1 "
               "false)\n"
               "  call void @llvm.memcpy.p0.p0.i64(ptr %y, ptr %x, i64 8, i1 "
               "false)\n"
               "  call void @llvm.memcpy.p0.p0.i64(ptr %x, ptr @table, i64 8, "
               "i1 false)\n"
               "  %c = getelementptr %struct.gap, ptr %y, i64 0, i32 1\n"
               "  %d = load i32, ptr %c\n  ret i32 %d"},
        // What is no whole number of the structs with a field.
        Itself{
            "%c = shl i64 %w, 2\n"
            "  call void @llvm.memset.p0.i64(ptr %p, i8 0, i64 %c, i1 "
            "false)\n"
            "  call void @llvm.memset.p0.i64(ptr %p, i8 0, i64 0, i1 false)\n"
            "  call void @llvm.memset.p0.i64(ptr %p, i8 0, i64 18, i1 false)\n"
            "  ret i32 1",
            "field struct.a 1"},
        Itself{"call void @llvm.memset.p0.i64(ptr %p, i8 0, i64 7, i1 false)\n"
               "  ret i32 1",
               "field struct.zero 0"},
        Itself{"%c = getelementptr i8, ptr %p, i64 4\n"
               "  %y = icmp eq i32 %a, 0\n"
               "  br i1 %y, label %one, label %two\n"
               "one:\n  br label %two\n"
               "two:\n  store i32 1, ptr %c\n  ret i32 1",
               "holds f is_any two"},
        // One of a variable whose address is known elsewhere.
        Itself{"%x = alloca i32\n  call void @take(ptr %x)\n"
               "  store i32 7, ptr %x\n  %z = icmp eq i32 %a, 0\n"
               "  br i1 %z, label %one, label %two\n"
               "one:\n  br label %two\n"
               "two:\n  %d = load i32, ptr %x\n  ret i32 %d",
               "holds f is_seven two"}));

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Machine, SameTest,
    testing::Values(
        Pair{"%c = freeze i32 %a\n ret i32 %c", "ret i32 %a"},
        // The old one does what is not defined, so the new one may do anything.
        Pair{"unreachable", "ret i32 1"}, Pair{"ret i32 undef", "ret i32 %a"},
        Pair{"%c = icmp sge i32 %a, %b\n %d = zext i1 %c to i32\n ret i32 %d",
             "%c = icmp sle i32 %b, %a\n %d = zext i1 %c to i32\n ret i32 %d"},
        Pair{"%c = icmp uge i32 %a, %b\n %d = zext i1 %c to i32\n ret i32 %d",
             "%c = icmp ule i32 %b, %a\n %d = zext i1 %c to i32\n ret i32 %d"},
        Pair{"store i32 1, ptr null\n ret i32 1", "ret i32 2"},
        Pair{"br label %next\nnext:\n  %c = udiv i32 %a, 0\n"
             "  br label %last\nlast:\n  ret i32 1",
             "ret i32 2"},
        Pair{"%c = icmp eq i32 %a, 0\n  %d = icmp eq i32 %b, 0\n"
             "  %e = xor i1 %c, %d\n  br i1 %e, label %one, label %two\n"
             "one:\n  ret i32 1\ntwo:\n  ret i32 2",
             "%c = icmp eq i32 %a, 0\n  %d = icmp eq i32 %b, 0\n"
             "  %e = xor i1 %c, %d\n  br i1 %e, label %one, label %two\n"
             "two:\n  ret i32 2\none:\n  ret i32 1"},
        // The new version promises more only where the old one never is.
        Pair{"%c = or i32 %b, 32\n  %d = shl i32 1, %c\n  ret i32 1",
             "%c = mul nuw i32 %a, %b\n  ret i32 1"}));

class DiffersTest : public testing::TestWithParam<Pair> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(DiffersTest, IsNotProven) {
  ASSERT_OK_AND_ASSIGN(auto failures,
                       Failures(GetParam().before, GetParam().now));
  EXPECT_THAT(failures, Not(IsEmpty()));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Machine, DiffersTest,
    testing::Values(Pair{"ret i32 %a", "ret i32 undef"},
                    Pair{"ret i32 1", "unreachable"},
                    Pair{"store i32 1, ptr %p\n ret i32 1",
                         "store i8 1, ptr %p\n ret i32 1"},
                    // One number that nobody set, and it cannot be two.
                    Pair{"%x = alloca i32\n %c = load i32, ptr %x\n"
                         " store i32 %c, ptr %p\n ret i32 %c",
                         "store i32 1, ptr %p\n ret i32 2"}));

struct Unknown {
  std::string_view body;
  std::string_view why;
  std::string_view spec = {};
};

class UnknownTest : public testing::TestWithParam<Unknown> {};

// What the tool does not know is not proven, even if both have it.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(UnknownTest, IsNotProven) {
  auto [body, why, spec] = GetParam();
  ASSERT_OK_AND_ASSIGN(auto failures, Failures(body, body, spec));
  EXPECT_THAT(failures, Contains(HasSubstr(why)));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Machine, UnknownTest,
    testing::Values(
        Unknown{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 %a\n"
                "  %d = load i32, ptr %c\n  ret i32 %d",
                "an unknown member"},
        Unknown{"%c = getelementptr i32, ptr %p, i64 0, i32 1\n"
                "  %d = load i32, ptr %c\n  ret i32 %d",
                "an unknown index"},
        Unknown{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 5\n"
                "  ret i32 1",
                "an unknown member"},
        Unknown{"%c = getelementptr %struct.b, ptr %p, i64 0, i32 1, i32 0\n"
                "  ret i32 1",
                "a part of struct.b.1", "field struct.b 1"},
        Unknown{"%c = getelementptr inbounds i8, ptr @take, i64 1\n"
                "  ret i32 1",
                "memory at @take"},
        Unknown{"store i32 1, ptr @take\n  ret i32 1", "memory at @take"},
        Unknown{"call void @llvm.memset.p0.i64(ptr @take, i8 0, i64 4, i1 "
                "false)\n  ret i32 1",
                "memory at @take"},
        Unknown{"call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr @take, i64 4, i1 "
                "false)\n  ret i32 1",
                "memory at @take"},
        Unknown{"%c = load i1, ptr %p\n  ret i32 1",
                "an integer of 1 bits in memory"},
        Unknown{"%c = load i24, ptr %p\n  ret i32 1",
                "an integer of 24 bits in memory"},
        Unknown{"store i40 1, ptr %p\n  ret i32 1",
                "an integer of 40 bits in memory"},
        // The address of a field that is kept apart is no address in the
        // memory, where any of these would look for it.
        Unknown{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
                "  call void @take(ptr %c)\n  ret i32 1",
                "the address of a field goes further", "field struct.a 1"},
        Unknown{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
                "  store ptr %c, ptr %q\n  ret i32 1",
                "the address of a field goes further", "field struct.a 1"},
        Unknown{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
                "  %d = getelementptr i8, ptr %c, i64 0\n  ret i32 1",
                "the address of a field goes further", "field struct.a 1"},
        Unknown{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
                "  %d = ptrtoint ptr %c to i32\n  ret i32 %d",
                "the address of a field goes further", "field struct.a 1"},
        Unknown{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
                "  %d = icmp eq i32 %a, 0\n"
                "  %e = select i1 %d, ptr %c, ptr %q\n  ret i32 1",
                "the address of a field goes further", "field struct.a 1"},
        Unknown{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
                "  br label %two\n"
                "two:\n  %d = phi ptr [ %c, %entry ]\n  ret i32 1",
                "the address of a field goes further", "field struct.a 1"},
        Unknown{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
                "  br label %two\n"
                "two:\n  store i32 1, ptr %c\n"
                "  %d = icmp eq i32 %a, 0\n"
                "  br i1 %d, label %two, label %out\nout:\n  ret i32 1",
                "the address of a field goes further", "field struct.a 1"},
        Unknown{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
                "  call void @llvm.memset.p0.i64(ptr %c, i8 0, i64 4, i1 "
                "false)\n  ret i32 1",
                "a fill or a copy of a field", "field struct.a 1"},
        // So does that of a variable that only its function uses.
        Unknown{"%x = alloca [4 x i32]\n"
                "  %c = getelementptr [4 x i32], ptr %x, i64 0, i64 %w\n"
                "  br label %two\n"
                "two:\n  store i32 1, ptr %c\n"
                "  %d = icmp eq i32 %a, 0\n"
                "  br i1 %d, label %two, label %out\nout:\n  ret i32 1",
                "the address of a part of a variable goes further"},
        // Whoever calls `f` is not told of a write to a field.
        Unknown{"%c = add i64 4, 4\n"
                "  call void @llvm.memset.p0.i64(ptr %p, i8 0, i64 %c, i1 "
                "false)\n  ret i32 1",
                "a use of struct.a.1 that is not seen", "field struct.a 1"},
        Unknown{"%c = add i64 4, 4\n"
                "  call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %q, i64 %c, i1 "
                "false)\n  ret i32 1",
                "a use of struct.a.1 that is not seen", "field struct.a 1"},
        Unknown{"%x = alloca %struct.gap\n"
                "  call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %x, i64 8, i1 "
                "false)\n  ret i32 1",
                "a copy of a field from a variable", "field struct.gap 1"},
        Unknown{"%x = alloca [8 x i8]\n"
                "  call void @llvm.memcpy.p0.p0.i64(ptr %x, ptr %p, i64 8, i1 "
                "false)\n  ret i32 1",
                "a copy of a field to a variable", "field struct.gap 1"},
        // A variable of another struct says nothing of the fields.
        Unknown{"%x = alloca %struct.other\n"
                "  call void @llvm.memcpy.p0.p0.i64(ptr %x, ptr %p, i64 8, i1 "
                "false)\n  ret i32 1",
                "a copy of a field to a variable", "field struct.a 1"},
        Unknown{"%x = alloca %struct.other\n"
                "  call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %x, i64 8, i1 "
                "false)\n  ret i32 1",
                "a copy of a field from a variable", "field struct.a 1"},
        Unknown{"%x = alloca %struct.gap\n"
                "  call void @llvm.memcpy.p0.p0.i64(ptr %x, ptr %x, i64 8, i1 "
                "false)\n  ret i32 1",
                "a copy of a variable to itself"},
        Unknown{"%x = alloca %struct.gap\n"
                "  call void @llvm.memcpy.p0.p0.i64(ptr %x, ptr @take, i64 8, "
                "i1 false)\n  ret i32 1",
                "memory at @take"},
        Unknown{"%x = alloca [2 x i32]\n"
                "  call void @llvm.memset.p0.i64(ptr %x, i8 0, i64 8, i1 "
                "false)\n"
                "  call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %x, i64 8, i1 "
                "false)\n  ret i32 1",
                "a copy of a field from a variable", "field struct.a 1"},
        Unknown{"call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr @table, i64 8, "
                "i1 false)\n  ret i32 1",
                "a copy of a field from a variable", "field struct.a 1"},
        // Several structs with a field, or with one that has a field.
        Unknown{"%c = mul i64 %w, 20\n"
                "  call void @llvm.memset.p0.i64(ptr %p, i8 0, i64 %c, i1 "
                "false)\n  ret i32 1",
                "of several structs", "field struct.a 1"},
        Unknown{"call void @llvm.memset.p0.i64(ptr %p, i8 0, i64 32, i1 "
                "false)\n  ret i32 1",
                "of several structs", "field struct.gap 1\nfield struct.a 1"},
        Unknown{"%c = mul i64 %w, 8\n"
                "  call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %q, i64 %c, i1 "
                "false)\n  ret i32 1",
                "of several structs", "field struct.a 1"},
        Unknown{"%c = mul i32 %a, 8\n  %d = add i32 %c, 16\n"
                "  %e = zext i32 %d to i64\n"
                "  call void @llvm.memset.p0.i64(ptr %p, i8 0, i64 %e, i1 "
                "false)\n  ret i32 1",
                "of several structs", "field struct.a 1"},
        Unknown{"%c = mul i64 %w, 2\n  %d = mul i32 %a, 4\n"
                "  %e = zext i32 %d to i64\n  %g = mul i64 %c, %e\n"
                "  call void @llvm.memset.p0.i64(ptr %p, i8 0, i64 %g, i1 "
                "false)\n  ret i32 1",
                "of several structs", "field struct.a 1"},
        // Half of an address, which has no number.
        Unknown{"%c = load i32, ptr @places\n  ret i32 %c",
                "a load of a part of an address"},
        Unknown{"%c = getelementptr i8, ptr @places, i64 12\n"
                "  %d = load i32, ptr %c\n  ret i32 %d",
                "a load of a part of an address"},
        Unknown{"%c = getelementptr i8, ptr @places, i64 4\n"
                "  %d = load i64, ptr %c\n  ret i32 1",
                "a load of a part of an address"},
        Unknown{"%c = trunc i32 %a to i8\n"
                "  call void @llvm.memset.p0.i64(ptr %p, i8 %c, i64 8, i1 "
                "false)\n  ret i32 1",
                "a fill of a field", "field struct.a 1"},
        Unknown{"%c = getelementptr %struct.c, ptr %p, i64 0, i32 0\n"
                "  %d = inttoptr i64 5 to ptr\n  store ptr %d, ptr %c\n"
                "  ret i32 1",
                "struct.c.0 may point to more", "field struct.c 0 extent 8"},
        Unknown{"%c = load %struct.a, ptr %p\n  ret i32 1",
                "a load of a struct"},
        Unknown{"store i32 1, ptr @table\n  ret i32 1",
                "a write to a constant"},
        Unknown{"%c = load i32, ptr @take\n  ret i32 %c", "memory at @take"},
        Unknown{"call void @llvm.trap()\n  ret i32 1", "a call of llvm.trap"},
        Unknown{"call void @llvm.memset.p0.i64(ptr %p, i8 0, i64 4, i1 "
                "true)\n  ret i32 1",
                "no plain memory"},
        Unknown{"call void @llvm.memset.p0.i64(ptr @table, i8 0, i64 4, i1 "
                "false)\n  ret i32 1",
                "a fill of a constant"},
        Unknown{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
                "  call void @llvm.memcpy.p0.p0.i64(ptr %q, ptr %c, i64 %w, i1 "
                "false)\n  ret i32 1",
                "a copy of a field", "field struct.a 1"},
        Unknown{"call void @llvm.memset.p0.i64(ptr %p, i8 1, i64 8, i1 "
                "false)\n  ret i32 1",
                "a fill of a field", "field struct.a 1"},
        Unknown{"%c = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
                "  %d = load i8, ptr %c\n  ret i32 1",
                "a use of a part of a field", "field struct.a 1"},
        Unknown{"%c = getelementptr %struct.b, ptr %p, i64 0, i32 1\n"
                "  ret i32 1",
                "a part of struct.b.1", "field struct.b 1"},
        Unknown{"br label %loop\nloop:\n  br label %loop",
                "a loop that the versions do not share", "apart f loop"}));

// A range of one number says what is read.
TEST(MachineTest, ARangeOfOneNumberIsThatNumber) {
  constexpr std::string_view kReads =
      "%c = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
      "  %d = load i32, ptr %c\n  ret i32 %d";
  ASSERT_OK_AND_ASSIGN(
      auto same, Failures(kReads, "ret i32 0", "field struct.a 1 range 0 0"));
  EXPECT_THAT(same, IsEmpty());
  ASSERT_OK_AND_ASSIGN(auto failures, Failures(kReads, "ret i32 0",
                                               "field struct.a 1 range 0 1"));
  EXPECT_THAT(failures, Not(IsEmpty()));
}

// What a field may be is known through a few stores of it, not through many.
TEST(MachineTest, AFieldIsKnownThroughAFewStores) {
  auto body = [](int stores) {
    std::string text;
    for (int i = 1; i <= stores; ++i) {
      absl::StrAppend(&text, "%c", i,
                      " = getelementptr %struct.a, ptr %p, i64 ", i,
                      ", i32 1\n  store i32 1, ptr %c", i, "\n  ");
    }
    return absl::StrCat(text,
                        "%c = getelementptr %struct.a, ptr %p, i64 %w, i32 1\n"
                        "  %d = load i32, ptr %c\n  %e = icmp eq i32 %d, 9\n"
                        "  %g = zext i1 %e to i32\n  ret i32 %g");
  };
  constexpr std::string_view kField = "field struct.a 1 5:6";
  ASSERT_OK_AND_ASSIGN(auto few, Failures(body(2), body(2), kField));
  EXPECT_THAT(few, IsEmpty());
  ASSERT_OK_AND_ASSIGN(auto many, Failures(body(25), body(25), kField));
  EXPECT_THAT(many, Not(IsEmpty()));
}

// Where a function is that was gone into.
TEST(MachineTest, AFailureSaysInWhatItIs) {
  constexpr std::string_view kCalls =
      "%c = call i32 @inner(i32 %a)\n  ret i32 %c";
  std::string wrong = With(kCalls);
  constexpr std::string_view kReturns = "ret i32 %x";
  size_t at = wrong.find(kReturns);
  wrong.replace(at, kReturns.size(), "%y = add nsw i32 %x, 1\n  ret i32 %x");
  ASSERT_OK_AND_ASSIGN(Module before, ParseModule(With(kCalls)));
  ASSERT_OK_AND_ASSIGN(Module now, ParseModule(wrong));
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("inline inner"));
  Solver solver(Z3_PATH);
  ASSERT_OK_AND_ASSIGN(Report report,
                       Compare(before, now, spec, solver, {.only = "f"}));
  EXPECT_THAT(report.functions.at(0).failures,
              Contains(HasSubstr("f/entry#1 > inner/entry: the new version")));
}

}  // namespace
}  // namespace bedrock
