// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a property of one program has to show, and what is undefined in one.
//
// No proof was tried, for the reasons in equivalence_test.cc.
#include <algorithm>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/str_split.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/property.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/status.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::AllOf;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::Gt;
using ::testing::HasSubstr;
using ::testing::Not;
using ::testing::SizeIs;
using ::testing::StartsWith;

// Answers `left` questions and no more.
class FailingSolver : public Solver {
 public:
  explicit FailingSolver(int left) : Solver(Z3_PATH), left_(left) {}
  absl::StatusOr<Answer> Ask(const std::string &question,
                             Effort effort) override {
    if (left_-- <= 0) return InternalErrorBuilder() << "no solver";
    return Solver::Ask(question, effort);
  }
  // How many more answers it would have given.
  int left() const { return left_; }

 private:
  int left_;
};

absl::StatusOr<Report> ProveText(std::string_view program,
                                 std::string_view spec_text,
                                 SpecWriter writer = SpecWriter::kAuthor) {
  ASSIGN_OR_RETURN(Spec spec, ParseSpec(spec_text, std::nullopt, writer));
  Solver solver(Z3_PATH);
  return Prove(program, spec, solver, {});
}

// Has no answer to anything.
class NoSolver : public Solver {
 public:
  NoSolver() : Solver(Z3_PATH) {}
  absl::StatusOr<Answer> Ask(const std::string & /*question*/,
                             Effort /*effort*/) override {
    return Answer::kUnknown;
  }
};

// What the pairs of it mean.
std::vector<std::string> AssumedOf(const Report &report) {
  std::vector<std::string> assumed;
  for (const auto &[pair, means] : report.assumptions) {
    assumed.insert(assumed.end(), means.begin(), means.end());
  }
  return assumed;
}

std::string FailuresOf(const Report &report) {
  std::string failures;
  for (const FunctionReport &function : report.functions) {
    absl::StrAppend(&failures, absl::StrJoin(function.failures, "\n"), "\n");
  }
  return failures;
}

// The body of a function that is defined as long as its number is below 4.
struct Undefined {
  std::string_view name;
  std::string_view body;
  std::string_view why;
};

std::string Program(std::string_view body) {
  return absl::StrCat(
      "declare void @llvm.memset.p0.i64(ptr, i8, i64, i1)\n"
      "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
      "declare void @llvm.memmove.p0.p0.i64(ptr, ptr, i64, i1)\n"
      "declare void @takes(ptr)\n"
      "define void @given(ptr nonnull align 4 dereferenceable(4) %p) {\n"
      "entry:\n  ret void\n}\n"
      "define i1 @few(i64 %a) {\nentry:\n"
      "  %few = icmp ult i64 %a, 4\n  ret i1 %few\n}\n"
      "define i1 @f(i64 %a) {\nentry:\n",
      body, "  ret i1 true\n}\n");
}

class UndefinedTest : public testing::TestWithParam<Undefined> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(UndefinedTest, IsNotProven) {
  std::string program = Program(GetParam().body);
  ASSERT_OK_AND_ASSIGN(Report few,
                       ProveText(program, "true f\nrequires f few"));
  EXPECT_THAT(FailuresOf(few), Not(HasSubstr(":")));
  ASSERT_OK_AND_ASSIGN(Report any, ProveText(program, "true f"));
  EXPECT_THAT(FailuresOf(any), HasSubstr(GetParam().why));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, UndefinedTest,
    testing::Values(
        Undefined{"Overflow", "  %b = add nsw i64 %a, 9223372036854775804\n",
                  "add nsw"},
        Undefined{"Shift", "  %b = shl i8 1, 3\n  %c = shl i64 1, %a\n", "shl"},
        Undefined{"Read",
                  "  %v = alloca [4 x i8]\n"
                  "  call void @takes(ptr %v)\n"
                  "  store i8 1, ptr %v\n"
                  "  %p = getelementptr i8, ptr %v, i64 %a\n"
                  "  %b = load i8, ptr %p\n  %one = icmp eq i8 %b, 1\n"
                  "  br i1 %one, label %other, label %end\n"
                  "other:\n  br label %end\nend:\n",
                  "a read of 1 bytes in &0:v"},
        Undefined{"Write",
                  "  %v = alloca [4 x i8]\n"
                  "  call void @takes(ptr %v)\n"
                  "  %p = getelementptr i8, ptr %v, i64 %a\n"
                  "  store i8 1, ptr %p\n",
                  "a write of 1 bytes in &0:v"},
        Undefined{"Fill",
                  "  %v = alloca [3 x i8]\n"
                  "  call void @takes(ptr %v)\n"
                  "  call void @llvm.memset.p0.i64(ptr %v, i8 0, i64 %a, "
                  "i1 false)\n",
                  "a write in &0:v"},
        Undefined{"CopyFrom",
                  "  %v = alloca [3 x i8]\n  %w = alloca [9 x i8]\n"
                  "  call void @takes(ptr %v)\n  call void @takes(ptr %w)\n"
                  "  %some = and i64 %a, 7\n"
                  "  call void @llvm.memcpy.p0.p0.i64(ptr %w, ptr %v, "
                  "i64 %some, i1 false)\n",
                  "a read in &0:v"},
        Undefined{"MoveFrom",
                  "  %v = alloca [3 x i8]\n  %w = alloca [9 x i8]\n"
                  "  call void @takes(ptr %v)\n  call void @takes(ptr %w)\n"
                  "  %some = and i64 %a, 7\n"
                  "  call void @llvm.memmove.p0.p0.i64(ptr %w, ptr %v, "
                  "i64 %some, i1 false)\n",
                  "a read in &0:v"},
        Undefined{"CopyToItself",
                  "  %v = alloca [9 x i8]\n"
                  "  call void @takes(ptr %v)\n  %some = and i64 %a, 7\n"
                  "  %p = getelementptr i8, ptr %v, i64 3\n"
                  "  call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %v, "
                  "i64 %some, i1 false)\n",
                  "a copy to a part of itself"},
        Undefined{"Address",
                  "  %v = alloca [3 x i8]\n"
                  "  call void @takes(ptr %v)\n"
                  "  %p = getelementptr inbounds i8, ptr %v, i64 %a\n",
                  "an address in &0:v"},
        Undefined{"Unaligned",
                  "  %v = alloca [16 x i8], align 8\n"
                  "  call void @takes(ptr %v)\n"
                  "  %four = udiv i64 %a, 4\n"
                  "  %some = and i64 %four, 7\n"
                  "  %p = getelementptr i8, ptr %v, i64 %some\n"
                  "  %b = load i32, ptr %p, align 4\n",
                  "at a multiple of 4"},
        Undefined{"Reference",
                  "  %v = alloca [8 x i8], align 4\n"
                  "  call void @takes(ptr %v)\n"
                  "  %four = udiv i64 %a, 4\n"
                  "  %more = shl i64 %four, 3\n"
                  "  %p = getelementptr i8, ptr %v, i64 %more\n"
                  "  call void @given(ptr %p)\n",
                  "a reference in &0:v"},
        Undefined{"Null",
                  "  %square = mul i64 %a, %a\n"
                  "  %four = icmp ugt i64 %square, 9\n"
                  "  br i1 %four, label %null, label %end\n"
                  "null:\n  %b = load i8, ptr null\n  br label %end\nend:\n",
                  "a use of memory at a constant address"},
        Undefined{"AddressFromNull",
                  "  %four = udiv i64 %a, 4\n"
                  "  %p = getelementptr inbounds i8, ptr null, i64 %four\n",
                  "an address in what a constant one is of"},
        Undefined{"CopyFromNull",
                  "  %v = alloca [8 x i8]\n  %some = and i64 %a, 7\n"
                  "  %four = udiv i64 %some, 4\n"
                  "  call void @llvm.memcpy.p0.p0.i64(ptr %v, ptr null, "
                  "i64 %four, i1 false)\n",
                  "a read at a constant address"},
        Undefined{"SaidToBeNone",
                  "  %four = icmp uge i64 %a, 4\n"
                  "  br i1 %four, label %none, label %end\n"
                  "none:\n  unreachable\nend:\n",
                  "a way that is said to be none"},
        Undefined{"NotSet",
                  "  %v = alloca i1\n  %few = icmp ult i64 %a, 4\n"
                  "  br i1 %few, label %set, label %use\n"
                  "set:\n  store i1 false, ptr %v\n  br label %use\n"
                  "use:\n  %b = load i1, ptr %v\n"
                  "  br i1 %b, label %other, label %end\n"
                  "other:\n  br label %end\nend:\n",
                  "a way that depends on what nothing set"}),
    [](const auto &each) { return std::string(each.param.name); });

constexpr std::string_view kCounts = R"(
declare i1 @outside()
define void @nothing_returned() {
entry:
  ret void
}
define i64 @count(i64 %n) {
entry:
  %i.addr = alloca i64
  store i64 0, ptr %i.addr
  br label %loop
loop:
  %a = load i64, ptr %i.addr
  %more = icmp ult i64 %a, %n
  br i1 %more, label %turn, label %end
turn:
  %b = add i64 %a, 1
  store i64 %b, ptr %i.addr
  br label %loop
end:
  ret i64 %a
}
define i1 @counts_all(i64 %n) {
entry:
  %all = call i64 @count(i64 %n)
  %same = icmp eq i64 %all, %n
  ret i1 %same
}
define i1 @not_past(i64 %i, i64 %n) {
entry:
  %kept = icmp ule i64 %i, %n
  ret i1 %kept
}
define i1 @below(i64 %i, i64 %n) {
entry:
  %kept = icmp ult i64 %i, %n
  ret i1 %kept
}
define i1 @again(i64 %n) {
entry:
  %a = call i1 @again(i64 %n)
  ret i1 %a
}
)";

TEST(PropertyTest, ALoopOfAnyLengthNeedsWhatHoldsInIt) {
  ASSERT_OK_AND_ASSIGN(Report report,
                       ProveText(kCounts,
                                 "true counts_all\nholds count not_past loop\n"
                                 "holds count below turn"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  ASSERT_OK_AND_ASSIGN(report, ProveText(kCounts, "true counts_all"));
  EXPECT_THAT(FailuresOf(report), HasSubstr("the results differ"));
  ASSERT_OK_AND_ASSIGN(
      report, ProveText(kCounts, "true counts_all\nholds count below loop"));
  EXPECT_THAT(FailuresOf(report), HasSubstr("below does not hold"));
}

TEST(PropertyTest, WhatFollowsInALoopIsAskedToo) {
  constexpr std::string_view kHeld =
      "true counts_all\nholds count not_past loop\nfollows count ";
  ASSERT_OK_AND_ASSIGN(
      Report report, ProveText(kCounts, absl::StrCat(kHeld, "not_past loop")));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr("not")));
  ASSERT_OK_AND_ASSIGN(report,
                       ProveText(kCounts, absl::StrCat(kHeld, "below loop")));
  EXPECT_THAT(FailuresOf(report), HasSubstr("below does not follow"));
}

// Counts to `%n` in a loop whose turn is `turn`, and has a number that is less
// after each by one.
std::string CountsBy(std::string_view turn) {
  return absl::StrCat(
      "define i1 @f(i64 %n) {\nentry:\n  %i.addr = alloca i64\n"
      "  %j.addr = alloca i64\n  store i64 0, ptr %j.addr\n"
      "  store i64 0, ptr %i.addr\n  br label %loop\nloop:\n"
      "  %a = load i64, ptr %i.addr\n  %more = icmp ult i64 %a, %n\n"
      "  br i1 %more, label %turn, label %end\nturn:\n",
      turn,
      "  store i64 %b, ptr %i.addr\n  br label %loop\nend:\n  ret i1 true\n}\n"
      "define i64 @left(i64 %i, i64 %n) {\nentry:\n"
      "  %left = sub i64 %n, %i\n  ret i64 %left\n}\n"
      "define i64 @done(i64 %i) {\nentry:\n  ret i64 %i\n}\n"
      "define i64 @left_of_odd(i64 %i, i64 %n) {\nentry:\n"
      "  %low = trunc i64 %n to i1\n"
      "  br i1 %low, label %odd, label %even\nodd:\n"
      "  %left = sub i64 %n, %i\n  ret i64 %left\neven:\n  ret i64 7\n}\n");
}

constexpr std::string_view kByOne = "  %b = add i64 %a, 1\n";
// None once `%i` is 5.
constexpr std::string_view kByOneOrNone =
    "  %five = icmp ne i64 %a, 5\n  %one = zext i1 %five to i64\n"
    "  %b = add i64 %a, %one\n";
constexpr std::string_view kByOneAfterALoop =
    "  br label %inner\ninner:\n  %c = load i64, ptr %j.addr\n"
    "  %d = add i64 %c, 1\n  store i64 %d, ptr %j.addr\n"
    "  %again = icmp ult i64 %d, %n\n"
    "  br i1 %again, label %inner, label %last\nlast:\n"
    "  %b = add i64 %a, 1\n";

struct Ended {
  std::string_view turn;
  std::string_view number;   // and the block
  std::string_view failure;  // none if it is proven
  bool is_answered = true;   // or the solver has no answer to anything
};

class EndedTest : public testing::TestWithParam<Ended> {};

// No proof: tried property_test on Prove, but Z3 is another program, which only
// its answers are known of.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(EndedTest, ALoopEndsByANumberThatIsLessAtEachTurn) {
  auto [turn, number, failure, is_answered] = GetParam();
  ASSERT_OK_AND_ASSIGN(Spec spec,
                       ParseSpec(absl::StrCat("true f\nends f ", number)));
  Solver z3(Z3_PATH);
  NoSolver none;
  ASSERT_OK_AND_ASSIGN(
      Report report, Prove(CountsBy(turn), spec, is_answered ? z3 : none, {}));
  if (failure.empty()) {
    EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  } else {
    EXPECT_THAT(FailuresOf(report), HasSubstr(failure));
  }
  EXPECT_NE(absl::StrContains(FailuresOf(report), "no answer"), is_answered);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, EndedTest,
    testing::Values(
        Ended{kByOne, "left loop", ""},
        Ended{kByOne, "done loop", "done is not less after a turn"},
        Ended{kByOne, "done loop", "done is not less after a turn", false},
        Ended{kByOneOrNone, "left loop", "left is not less after a turn"},
        // It is less on one of the ways through the number alone.
        Ended{kByOne, "left_of_odd loop",
              "left_of_odd is not less after a turn"},
        // Nothing says what it was before the loop in the turn.
        Ended{kByOneAfterALoop, "left loop",
              "not known to end, as a turn stops at "},
        Ended{kByOne, "left turn",
              "the proof never stops at turn, so nothing checks left there"}));

TEST(PropertyTest, WhatACallerGivesIsTakenForGranted) {
  ASSERT_OK_AND_ASSIGN(Report report, ProveText(R"(
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
declare void @takes(ptr)
define i32 @reads(ptr align 4 dereferenceable(4) %p) #0 {
entry:
  %a = load i32, ptr %p, align 4
  ret i32 %a
}
define i1 @is_one(ptr %p) {
entry:
  %a = load i32, ptr %p, align 4
  %one = icmp eq i32 %a, 1
  ret i1 %one
}
define i1 @f(ptr %p, ptr %q, ptr %g) {
entry:
  %v = alloca i32
  call void @takes(ptr %v)
  %a = call i32 @reads(ptr %p)
  call void @llvm.memcpy.p0.p0.i64(ptr %v, ptr %p, i64 4, i1 false)
  call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %v, i64 4, i1 false)
  call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %q, i64 4, i1 false)
  call void %g()
  ret i1 true
}
attributes #0 = { memory(read) }
)",
                                                "true f\nrequires f is_one"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  for (std::string_view granted :
       {"a read of 4 bytes is", "a read of 4 bytes at a multiple of 4 is",
        "a reference is", "something align 4 is",
        "a copy to a part of itself is", "a call of reads, memory(read) is"}) {
    EXPECT_THAT(AssumedOf(report),
                Contains(HasSubstr(absl::StrCat(granted, " defined"))));
  }
}

// What says that there is a whole object at a parameter, and a function to
// give one.
constexpr std::string_view kWholes =
    "declare i1 @bedrock_is_object(ptr, i64)\n"
    "define i1 @whole(ptr %p) {\nentry:\n"
    "  %is = call i1 @bedrock_is_object(ptr %p, i64 8)\n"
    "  ret i1 %is\n}\n"
    "define i1 @whole_if_any(ptr %p) {\nentry:\n"
    "  %none = icmp eq ptr %p, null\n"
    "  %is = call i1 @bedrock_is_object(ptr %p, i64 8)\n"
    "  %or = or i1 %none, %is\n  ret i1 %or\n}\n"
    "define i1 @wholes(ptr %p, ptr %q) {\nentry:\n"
    "  %is = call i1 @bedrock_is_object(ptr %p, i64 8)\n"
    "  %is_too = call i1 @bedrock_is_object(ptr %q, i64 16)\n"
    "  %both = and i1 %is, %is_too\n  ret i1 %both\n}\n"
    "define i1 @alike(ptr %p, ptr %q) {\nentry:\n"
    "  %is = call i1 @bedrock_is_object(ptr %p, i64 8)\n"
    "  %is_too = call i1 @bedrock_is_object(ptr %q, i64 8)\n"
    "  %both = and i1 %is, %is_too\n  ret i1 %both\n}\n"
    "define i1 @one_is_whole(ptr %p, ptr %q) {\nentry:\n"
    "  %is = call i1 @bedrock_is_object(ptr %p, i64 8)\n"
    "  %is_too = call i1 @bedrock_is_object(ptr %q, i64 8)\n"
    "  %or = or i1 %is, %is_too\n  ret i1 %or\n}\n"
    "define void @asks(ptr %p) {\nentry:\n  ret void\n}\n";

// Of a whole program: what is not so, or what is only taken for granted.
struct Said {
  std::string_view name;
  std::string_view program;
  std::string_view failure;
  std::string_view granted = {};
  std::string_view more = {};  // of the specification
};

class SaidTest : public testing::TestWithParam<Said> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(SaidTest, IsNotPassedOver) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(absl::StrCat("declare void @takes(ptr)\n"
                             "declare void @llvm.lifetime.start.p0(ptr)\n"
                             "declare void @llvm.lifetime.end.p0(ptr)\n",
                             kWholes, GetParam().program),
                absl::StrCat("true f\n", GetParam().more)));
  if (GetParam().failure.empty()) {
    EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
    EXPECT_THAT(AssumedOf(report), Contains(HasSubstr(GetParam().granted)));
  } else {
    EXPECT_THAT(FailuresOf(report), HasSubstr(GetParam().failure));
  }
}

constexpr std::string_view kMember =
    "%struct.s = type { i32, i32 }\n"
    "define i1 @f(ptr %given, i1 %null) {\nentry:\n"
    "  %p = select i1 %null, ptr null, ptr %given\n"
    "  br i1 %null, label %of_null, label %of_given\n"
    "of_null:\n"
    "  %q = getelementptr inbounds %struct.s, ptr null, i32 0, i32 1\n"
    "  %a = load i32, ptr %q, align 4\n  ret i1 true\n"
    "of_given:\n"
    "  %r = getelementptr inbounds %struct.s, ptr %given, i32 0, i32 1\n"
    "  %b = load i32, ptr %r, align 4\n  %c = icmp ult i32 %b, 6\n"
    "  ret i1 %c\n}\n";

// Parts of variables that a loop leaves as they are, unset where %some is not
// 0, and memory that the caller gives, which is none of them.
constexpr std::string_view kParts = R"(
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
define void @walk(i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %turn ]
  %more = icmp ult i64 %i, %n
  br i1 %more, label %turn, label %end
turn:
  %next = add i64 %i, 1
  br label %loop
end:
  ret void
}
define i1 @f(i64 %n, ptr %given) {
entry:
  %x = alloca [4 x i32], align 4
  %y = alloca [4 x i32], align 4
  %z = alloca [4 x i32], align 4
  %w = alloca [4 x i32], align 4
  %one_of = select i1 true, ptr %y, ptr %z
  store i32 1, ptr %x, align 4
  store i32 1, ptr %y, align 4
  store i32 1, ptr %w, align 4
  call void @llvm.memcpy.p0.p0.i64(ptr align 4 %z, ptr align 4 %y, i64 16, i1 false)
  %some = and i64 %n, 3
  %w_at = getelementptr i32, ptr %w, i64 %some
  %e = load i32, ptr %w_at, align 4
  %small = icmp ult i64 %some, 2
  call void @walk(i64 %some)
  %g = load i32, ptr %given, align 4
  %of_given = icmp eq i32 %g, 0
  br i1 %of_given, label %go_on, label %go_on
go_on:
  %other_one = and i64 %n, 3
  %x_at = getelementptr i32, ptr %x, i64 %other_one
  %a = load i32, ptr %x_at, align 4
  %b = add i32 %a, %e
  %c = icmp eq i32 %b, 0
  br i1 %c, label %one, label %other
one:
  ret i1 true
other:
  ret i1 true
}
)";

// A loop with %body in each turn, after %before and with %after at its end.
std::string Around(std::string_view before, std::string_view body,
                   std::string_view after) {
  return absl::StrCat(
      "@global = external global i32\n@weak = extern_weak global i32\n"
      "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
      "declare void @llvm.memset.p0.i64(ptr, i8, i64, i1)\n"
      "declare void @takes(ptr)\n"
      "define void @given(ptr nonnull %p) {\nentry:\n  ret void\n}\n"
      "define i1 @few(i64 %n, ptr %p) {\nentry:\n"
      "  %a = load i32, ptr %p, align 4\n  %one = icmp eq i32 %a, 1\n"
      "  %few = icmp ult i64 %n, 4\n  %both = and i1 %one, %few\n"
      "  %more = add i64 %n, 1\n  %bits = xor i64 %n, %more\n"
      "  %low = icmp ult i64 %bits, 8\n  %all = and i1 %both, %low\n"
      "  ret i1 %all\n}\n"
      "define i1 @f(i64 %n, ptr %p, ptr %q) {\nentry:\n",
      before,
      "  br label %loop\nloop:\n"
      "  %i = phi i64 [ 0, %entry ], [ %next, %turn ]\n"
      "  %more = icmp ult i64 %i, %n\n"
      "  br i1 %more, label %turn, label %end\nturn:\n",
      body, "  %next = add i64 %i, 1\n  br label %loop\nend:\n", after,
      "  ret i1 %c\n}\n");
}

// What holds after a loop, with nothing said of it, and what no longer does if
// the loop has `spoils`.
struct Kept {
  std::string_view name;
  std::string_view before;
  std::string_view spoils;
  std::string_view after;
};

class KeptTest : public testing::TestWithParam<Kept> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(KeptTest, UnlessTheLoopChangesIt) {
  const auto &[name, before, spoils, after] = GetParam();
  constexpr std::string_view kSpec = "true f\nrequires f few";
  ASSERT_OK_AND_ASSIGN(Report report,
                       ProveText(Around(before, "", after), kSpec));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  ASSERT_OK_AND_ASSIGN(report, ProveText(Around(before, spoils, after), kSpec));
  EXPECT_THAT(FailuresOf(report), HasSubstr("the results differ"));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, KeptTest,
    testing::Values(Kept{"WordOfAVariable",
                         "  %v = alloca [2 x i64], align 8\n"
                         "  call void @takes(ptr %v)\n"
                         "  %w = getelementptr i64, ptr %v, i64 1\n"
                         "  store i64 %n, ptr %w, align 8\n",
                         "  store i64 %i, ptr %w, align 8\n",
                         "  %a = load i64, ptr %w, align 8\n"
                         "  %c = icmp eq i64 %a, %n\n"},
                    Kept{"MemoryOfACaller", "",
                         "  store i32 0, ptr %q, align 4\n",
                         "  %b = load i32, ptr %p, align 4\n"
                         "  %c = icmp eq i32 %b, 1\n"}),
    [](const auto &each) { return std::string(each.param.name); });

TEST(PropertyTest, WhatIsKnownOfTheArgumentsHoldsAfterALoop) {
  constexpr std::string_view kIsFew = "  %c = icmp ult i64 %n, 4\n";
  // %q may be anywhere, so nothing is known of the memory then.
  constexpr std::string_view kBefore = "  store i32 0, ptr %q, align 4\n";
  constexpr std::string_view kAfter =
      "  br label %again\nagain:\n"
      "  %j = phi i64 [ 0, %end ], [ %j_next, %more_j ]\n"
      "  %j_next = add i64 %j, 1\n  %b = load i32, ptr %q, align 4\n"
      "  %seven = icmp eq i32 %b, 7\n"
      "  br i1 %seven, label %more_j, label %other\n"
      "other:\n  br label %more_j\nmore_j:\n"
      "  %low = icmp ult i64 %j, 5\n"
      "  br i1 %low, label %again, label %last\nlast:\n"
      "  br label %third\nthird:\n"
      "  %k = phi i64 [ 0, %last ], [ 1, %third ]\n"
      "  %is_first = icmp eq i64 %k, 0\n"
      "  br i1 %is_first, label %third, label %done\ndone:\n"
      "  %late = alloca i32, align 4\n  call void @takes(ptr %late)\n";
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(Around(kBefore, "", absl::StrCat(kAfter, kIsFew)),
                "true f\nrequires f few"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  // Only one of the ways to the loop knows it.
  ASSERT_OK_AND_ASSIGN(report, ProveText(R"(
define i1 @f(i64 %n) {
entry:
  %few = icmp ult i64 %n, 4
  br i1 %few, label %loop, label %other
other:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ 0, %other ], [ %next, %turn ]
  %more = icmp ult i64 %i, %n
  br i1 %more, label %turn, label %end
turn:
  %next = add i64 %i, 1
  br label %loop
end:
  ret i1 %few
}
)",
                                         "true f"));
  EXPECT_THAT(FailuresOf(report), HasSubstr("the results differ"));
}

// They may be one, and need not be. So nothing may rest on either. A linker may
// also keep the text of one string as the end of another.
TEST(PropertyTest, NothingIsKnownOfWhereTwoEqualConstantsAre) {
  for (std::string_view two :
       {"@a, @b", "getelementptr (i8, ptr @abc, i64 1), @bc",
        "getelementptr (i8, ptr @abc, i64 2), getelementptr (i8, ptr @bc, i64 "
        "1)"}) {
    for (std::string_view is : {"eq", "ne"}) {
      ASSERT_OK_AND_ASSIGN(
          Report report,
          ProveText(
              absl::StrCat(
                  "@a = private unnamed_addr constant i32 7\n"
                  "@b = private unnamed_addr constant i32 7\n"
                  "@abc = private unnamed_addr constant [4 x i8] c\"abc\\00\"\n"
                  "@bc = private unnamed_addr constant [3 x i8] c\"bc\\00\"\n"
                  "define i1 @f() {\nentry:\n  %c = icmp ",
                  is, " ptr ", two, "\n  ret i1 %c\n}\n"),
              "true f"));
      EXPECT_THAT(FailuresOf(report), HasSubstr("the results differ"))
          << is << " " << two;
    }
  }
}

TEST(PropertyTest, AnAddressInAConstantIsMadeFromNoOtherObject) {
  auto made_from = [](std::string_view base) {
    return ProveText(
        absl::StrCat("@a = internal constant [2 x i32] [i32 1, i32 2]\n"
                     "@b = internal constant [2 x i32] [i32 3, i32 4]\n"
                     "define void @g() {\nentry:\n  ret void\n}\n"
                     "define i1 @f() {\nentry:\n"
                     "  %to = ptrtoint ptr @a to i64\n"
                     "  %from = ptrtoint ptr ",
                     base,
                     " to i64\n  %far = sub i64 %to, %from\n"
                     "  %past = add i64 %far, 4\n"
                     "  %p = getelementptr inbounds i8, ptr ",
                     base, ", i64 %past\n  ret i1 true\n}\n"),
        "true f");
  };
  ASSERT_OK_AND_ASSIGN(Report report, made_from("@a"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  ASSERT_OK_AND_ASSIGN(report, made_from("@b"));
  EXPECT_THAT(FailuresOf(report), HasSubstr("an address made from another"));
  ASSERT_OK_AND_ASSIGN(report, made_from("@g"));
  EXPECT_THAT(FailuresOf(report), HasSubstr("memory at"));
}

TEST(PropertyTest, OnlyAWeakGlobalMayBeNull) {
  auto gives = [](std::string_view name) {
    return ProveText(
        Around(absl::StrCat("  call void @given(ptr ", name, ")\n"), "",
               "  %c = icmp eq i64 %n, %n\n"),
        "true f");
  };
  ASSERT_OK_AND_ASSIGN(Report report, gives("@global"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  ASSERT_OK_AND_ASSIGN(report, gives("@weak"));
  EXPECT_THAT(FailuresOf(report), HasSubstr("something nonnull"));
}

TEST(PropertyTest, AWeakGlobalIsThereWhereItIsNotNull) {
  auto stores = [](std::string_view place) {
    return ProveText(
        absl::StrCat(
            "@weak = extern_weak global i32\n"
            "define i1 @f() {\nentry:\n"
            "  %is = icmp ne ptr @weak, null\n"
            "  br i1 %is, label %some, label %none\nsome:\n",
            place == "some" ? "  store i32 1, ptr @weak, align 1\n" : "",
            "  ret i1 true\nnone:\n",
            place == "none" ? "  store i32 1, ptr @weak, align 1\n" : "",
            "  ret i1 true\n}\n"),
        "true f");
  };
  ASSERT_OK_AND_ASSIGN(Report report, stores("some"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  EXPECT_THAT(report.assumptions, testing::IsEmpty());
  ASSERT_OK_AND_ASSIGN(report, stores("none"));
  EXPECT_THAT(FailuresOf(report), HasSubstr("a write of 4 bytes"));
}

// Nor may what is behind its last byte, but nothing further is known.
TEST(PropertyTest, NoByteOfAGlobalIsAtNull) {
  auto gives = [](std::string_view place) {
    return ProveText(Around(absl::StrCat("  %r = getelementptr i8, ptr ", place,
                                         "\n  call void @given(ptr %r)\n"),
                            "", "  %c = icmp eq i64 %n, %n\n"),
                     "true f");
  };
  ASSERT_OK_AND_ASSIGN(Report report, gives("@global, i64 4"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  for (std::string_view place : {"@global, i64 5", "@global, i64 -1",
                                 "@global, i64 %n", "@weak, i64 4"}) {
    ASSERT_OK_AND_ASSIGN(report, gives(place));
    EXPECT_THAT(FailuresOf(report), HasSubstr("something nonnull")) << place;
  }
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, SaidTest,
    testing::Values(
        // It may be null, so this is no proof that it is in `%v`.
        Said{"CopyFromEither",
             "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
             "define i1 @f(i1 %null) {\nentry:\n"
             "  %v = alloca i64, align 8\n  %w = alloca i64, align 8\n"
             "  store i64 1, ptr %v, align 8\n"
             "  %p = select i1 %null, ptr null, ptr %v\n"
             "  call void @llvm.memcpy.p0.p0.i64(ptr %w, ptr %p, i64 8, "
             "i1 false)\n  ret i1 true\n}\n",
             "", "a read is"},
        // %rem of the loop hides that of its caller, but only until it is dead.
        Said{"NameOfAnother",
             "define void @walk(i32 %n, ptr %out) {\nentry:\n"
             "  br label %loop\nloop:\n"
             "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
             "  %more = icmp ult i32 %i, %n\n"
             "  br i1 %more, label %turn, label %end\nturn:\n"
             "  %rem = urem i32 %i, 7\n  %sum = add i32 %i, %rem\n"
             "  store i32 %sum, ptr %out, align 4\n"
             "  %next = add i32 %i, 1\n  br label %loop\n"
             "end:\n  ret void\n}\n"
             "define i1 @small(i32 %rem) {\nentry:\n"
             "  %c = icmp ult i32 %rem, 7\n  ret i1 %c\n}\n"
             "define i1 @f(i32 %n) {\nentry:\n  %rem = alloca i32, align 4\n"
             "  store i32 0, ptr %rem, align 4\n"
             "  call void @walk(i32 %n, ptr %rem)\n"
             "  %a = load i32, ptr %rem, align 4\n"
             "  %c = icmp ult i32 %a, 7\n  ret i1 %c\n}\n",
             "small does not hold", "", "holds walk small loop"},
        Said{"ResultOfNothing", "define i1 @f() {\nentry:\n  ret i1 undef\n}\n",
             "a result that depends on what nothing set"},
        Said{"MemberOfNull", kMember, "a use of memory at a constant address",
             "", "field struct.s 1"},
        Said{"RangeOfGiven",
             "%struct.s = type { i32, i32 }\n"
             "define i1 @f(ptr %p) {\nentry:\n"
             "  %r = getelementptr inbounds %struct.s, ptr %p, i32 0, i32 1\n"
             "  %b = load i32, ptr %r, align 4\n  %c = icmp ult i32 %b, 6\n"
             "  ret i1 %c\n}\n",
             "", "it keeps to its limits in the memory that is given",
             "field struct.s 1 range 0 5"},
        Said{"TooSmallAReturnedStruct",
             "%struct.s = type { i32, i32 }\n"
             "define void @g(ptr sret(%struct.s) align 4 %r) {\nentry:\n"
             "  ret void\n}\n"
             "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
             "  call void @g(ptr sret(%struct.s) align 4 %v)\n"
             "  ret i1 true\n}\n",
             "a struct in "},
        // What a function was given and leaves dead is unset after it.
        Said{"ReadOfADeadStruct",
             "define void @g(ptr dead_on_return(4) %p) {\nentry:\n"
             "  ret void\n}\n"
             "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
             "  store i32 1, ptr %v, align 4\n"
             "  call void @g(ptr dead_on_return(4) %v)\n"
             "  %a = load i32, ptr %v, align 4\n  %c = icmp eq i32 %a, 1\n"
             "  ret i1 %c\n}\n",
             "depends on what nothing set"},
        // Without a number all of the variable is dead, also what is before.
        Said{"ReadOfADeadStructOfNoSaidSize",
             "define void @g(ptr dead_on_return %p) {\nentry:\n"
             "  ret void\n}\n"
             "define i1 @f() {\nentry:\n  %v = alloca i64, align 8\n"
             "  store i64 1, ptr %v, align 8\n"
             "  %p = getelementptr i8, ptr %v, i64 4\n"
             "  call void @g(ptr dead_on_return %p)\n"
             "  %a = load i32, ptr %v, align 8\n  %c = icmp eq i32 %a, 1\n"
             "  ret i1 %c\n}\n",
             "depends on what nothing set"},
        // A linker script may give a global of another file the same address.
        Said{"AGlobalThatIsElsewhereDefined",
             "@one = global i32 0, align 4\n@two = external global i32\n"
             "define i1 @f() {\nentry:\n"
             "  store i32 1, ptr @one, align 4\n"
             "  store i32 2, ptr @two, align 4\n"
             "  %a = load i32, ptr @one, align 4\n"
             "  %c = icmp eq i32 %a, 1\n  ret i1 %c\n}\n",
             "the results differ"},
        // A global and a register may have one name.
        Said{"AGlobalNamedAsTheAddressOfAnAllocator",
             "%struct.a = type { ptr, ptr }\n"
             "@ops = global ptr null, align 8\n"
             "define i1 @f(ptr %s) {\nentry:\n"
             "  %ops = getelementptr %struct.a, ptr %s, i32 0, i32 0\n"
             "  %g = load ptr, ptr @ops, align 8\n"
             "  %p = call ptr %g(i64 4)\n"
             "  %none = icmp eq ptr %p, null\n"
             "  br i1 %none, label %end, label %read\nread:\n"
             "  %b = load i8, ptr %p, align 1\n"
             "  %c = icmp eq i8 %b, 0\n  ret i1 %c\n"
             "end:\n  ret i1 true\n}\n",
             "the results differ", "", "allocator struct.a 0 0"},
        Said{"ARegisterNamedAsAFunctionOfAProperty",
             "define i1 @f(ptr %bedrock_has_object) {\nentry:\n"
             "  %v = alloca i64, align 8\n"
             "  %is = call i1 %bedrock_has_object(ptr %v, i64 8)\n"
             "  ret i1 %is\n}\n",
             "the results differ"},
        // What a function has to be given is proven of a variable, by its size.
        Said{"TooSmallAnObject",
             "declare i1 @bedrock_has_object(ptr, i64)\n"
             "define i1 @there(ptr %p) {\nentry:\n"
             "  %is = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
             "  ret i1 %is\n}\n"
             "define void @g(ptr %p) {\nentry:\n  ret void\n}\n"
             "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
             "  call void @g(ptr %v)\n  ret i1 true\n}\n",
             "g is not called as the specification says", "",
             "trusted g\nrequires g there"},
        // The call before may have ended what the caller of `f` gave.
        Said{"AnObjectThatMayHaveEnded",
             "declare i1 @bedrock_has_object(ptr, i64)\n"
             "define i1 @there(ptr %p) {\nentry:\n"
             "  %is = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
             "  ret i1 %is\n}\n"
             "define void @g(ptr %p) {\nentry:\n  ret void\n}\n"
             "define i1 @f(ptr %p) {\nentry:\n"
             "  call void @takes(ptr null)\n"
             "  call void @g(ptr %p)\n  ret i1 true\n}\n",
             "g is not called as the specification says", "",
             "requires f there\ntrusted g\nrequires g there"},
        Said{"AnEndedObject",
             "declare i1 @bedrock_has_object(ptr, i64)\n"
             "define i1 @there(ptr %p) {\nentry:\n"
             "  %is = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
             "  ret i1 %is\n}\n"
             "define void @g(ptr %p) {\nentry:\n  ret void\n}\n"
             "define i1 @f() {\nentry:\n  %v = alloca i64, align 8\n"
             "  call void @llvm.lifetime.start.p0(ptr %v)\n"
             "  call void @llvm.lifetime.end.p0(ptr %v)\n"
             "  call void @g(ptr %v)\n  ret i1 true\n}\n",
             "g is not called as the specification says", "",
             "trusted g\nrequires g there"},
        // What the program itself has stored is not given.
        Said{"ANumberThatIsNotInItsRange",
             "define i1 @f(i8 %n) {\n"
             "entry:\n"
             "  %v = alloca i8, align 1\n"
             "  %few = and i8 %n, 3\n"
             "  store i8 %few, ptr %v, align 1\n"
             "  %a = load i8, ptr %v, align 1, !range !0\n"
             "  ret i1 true\n"
             "}\n"
             "!0 = !{i8 0, i8 2}\n",
             "may be undefined: a number of a range"},
        Said{"AStoreThatMayBeOfTheNumber",
             "define i1 @f(ptr dereferenceable(8) %p, ptr dereferenceable(8) "
             "%q) {\n"
             "entry:\n"
             "  store i8 2, ptr %q, align 1\n"
             "  %a = load i8, ptr %p, align 1, !range !0\n"
             "  %c = icmp ult i8 %a, 2\n"
             "  ret i1 %c\n"
             "}\n"
             "!0 = !{i8 0, i8 2}\n",
             "may be undefined: a number of a range"},
        // Nor is what can't be: everything would follow from it.
        Said{"AGivenNumberThatIsNeverInItsRange",
             "define i1 @is_five(ptr %p) {\n"
             "entry:\n"
             "  %a = load i8, ptr %p, align 1\n"
             "  %c = icmp eq i8 %a, 5\n"
             "  ret i1 %c\n"
             "}\n"
             "define i1 @f(ptr %p) {\n"
             "entry:\n"
             "  %a = load i8, ptr %p, align 1, !range !0\n"
             "  ret i1 true\n"
             "}\n"
             "!0 = !{i8 0, i8 2}\n",
             "may be undefined: a number of a range", "", "requires f is_five"},
        // Two objects of one size may be one.
        Said{"AnObjectThatMayBeTheOther",
             "define i1 @f(ptr %p, ptr %q) {\n"
             "entry:\n"
             "  store i64 1, ptr %p, align 1\n"
             "  store i64 2, ptr %q, align 1\n"
             "  %a = load i64, ptr %p, align 1\n"
             "  %c = icmp eq i64 %a, 1\n"
             "  ret i1 %c\n"
             "}\n",
             "the results differ", "", "requires f alike"},
        // Nothing follows for one of two, of which only one is known to be.
        Said{"OneOfTwoObjectsAndAGlobal",
             "@one = global i32 0, align 4\n"
             "define i1 @f(ptr %p, ptr %q) {\nentry:\n"
             "  store i32 1, ptr @one, align 1\n"
             "  store i64 2, ptr %p, align 1\n"
             "  %a = load i32, ptr @one, align 1\n"
             "  %c = icmp eq i32 %a, 1\n  ret i1 %c\n}\n",
             "the results differ", "", "requires f one_is_whole"},
        // A part of an object is not the whole of it.
        Said{"TheFirstPartOfAnObject",
             "define i1 @f() {\n"
             "entry:\n"
             "  %v = alloca [2 x i64], align 8\n"
             "  call void @asks(ptr %v)\n"
             "  ret i1 true\n"
             "}\n",
             "asks is not called as the specification says", "",
             "trusted asks\nrequires asks whole"},
        Said{"TheEndOfAnObject",
             "define i1 @f() {\n"
             "entry:\n"
             "  %v = alloca i64, align 8\n"
             "  %p = getelementptr i8, ptr %v, i64 4\n"
             "  call void @asks(ptr %p)\n"
             "  ret i1 true\n"
             "}\n",
             "asks is not called as the specification says", "",
             "trusted asks\nrequires asks whole"},
        Said{"TheFirstPartOfAGlobal",
             "@one = global [2 x i64] zeroinitializer, align 8\n"
             "define i1 @f() {\n"
             "entry:\n"
             "  call void @asks(ptr @one)\n"
             "  ret i1 true\n"
             "}\n",
             "asks is not called as the specification says", "",
             "trusted asks\nrequires asks whole"},
        Said{"AGlobalThatMayHaveTwoNames",
             "@one = external global i64\n"
             "define i1 @f() {\n"
             "entry:\n"
             "  call void @asks(ptr @one)\n"
             "  ret i1 true\n"
             "}\n",
             "asks is not called as the specification says", "",
             "trusted asks\nrequires asks whole"},
        Said{"AWholeObjectThatMayHaveEnded",
             "define i1 @f(ptr %p) {\n"
             "entry:\n"
             "  call void @takes(ptr null)\n"
             "  call void @asks(ptr %p)\n"
             "  ret i1 true\n"
             "}\n",
             "asks is not called as the specification says", "",
             "requires f whole\ntrusted asks\nrequires asks whole"},
        Said{"AWholeObjectThatHasEnded",
             "define i1 @f() {\n"
             "entry:\n"
             "  %v = alloca i64, align 8\n"
             "  call void @llvm.lifetime.start.p0(ptr %v)\n"
             "  call void @llvm.lifetime.end.p0(ptr %v)\n"
             "  call void @asks(ptr %v)\n"
             "  ret i1 true\n"
             "}\n",
             "asks is not called as the specification says", "",
             "trusted asks\nrequires asks whole"},
        Said{"AFunctionIsNoObject",
             "declare i1 @bedrock_has_object(ptr, i64)\n"
             "define i1 @there(ptr %p) {\nentry:\n"
             "  %is = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
             "  ret i1 %is\n}\n"
             "define void @g(ptr %p) {\nentry:\n  ret void\n}\n"
             "define i1 @f() {\nentry:\n"
             "  call void @g(ptr @there)\n  ret i1 true\n}\n",
             "g is not called as the specification says", "",
             "trusted g\nrequires g there"},
        Said{"LargeEnoughAnObject",
             "declare i1 @bedrock_has_object(ptr, i64)\n"
             "define i1 @there(ptr %p) {\nentry:\n"
             "  %is = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
             "  ret i1 %is\n}\n"
             "define void @g(ptr %p) {\nentry:\n  ret void\n}\n"
             "define i1 @f() {\nentry:\n  %v = alloca i64, align 4\n"
             "  call void @g(ptr %v)\n  ret i1 true\n}\n",
             "", "g", "trusted g\nrequires g there"},
        Said{"ExtentOfGiven",
             "%struct.s = type { ptr, i32 }\n"
             "define i1 @f(ptr %p) {\nentry:\n"
             "  %r = getelementptr inbounds %struct.s, ptr %p, i32 0, i32 0\n"
             "  %b = load ptr, ptr %r, align 8\n  ret i1 true\n}\n",
             "", "it keeps to its limits in the memory that is given",
             "field struct.s 0 extent 8"},
        Said{"NotSetAfterALoop",
             "define i1 @f(i32 %n, ptr %given) {\nentry:\n"
             "  store i32 1, ptr %given, align 4\n"
             "  %x = alloca i32, align 4\n"
             "  br label %loop\nloop:\n"
             "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
             "  %more = icmp ult i32 %i, %n\n"
             "  br i1 %more, label %turn, label %end\nturn:\n"
             "  %next = add i32 %i, 1\n  br label %loop\nend:\n"
             "  %a = load i32, ptr %x, align 4\n  %c = icmp eq i32 %a, 0\n"
             "  br i1 %c, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "", "a way that depends on what may be unset is"},
        Said{"MemberNotSetAfterALoop",
             "%struct.s = type { i32, i32 }\n"
             "define i1 @f(i32 %n) {\nentry:\n"
             "  %x = alloca %struct.s, align 4\n"
             "  %y = alloca i32, align 4\n  call void @takes(ptr %y)\n"
             "  store i32 1, ptr %x, align 4\n"
             "  br label %loop\nloop:\n"
             "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
             "  %more = icmp ult i32 %i, %n\n"
             "  br i1 %more, label %turn, label %end\nturn:\n"
             "  %next = add i32 %i, 1\n  br label %loop\nend:\n"
             "  %some = and i32 %i, 1\n"
             "  %p = getelementptr i32, ptr %x, i32 %some\n"
             "  %q = getelementptr i32, ptr %y, i32 %some\n"
             "  store i32 1, ptr %y, align 4\n"
             "  %a = load i32, ptr %p, align 4\n  %c = icmp eq i32 %a, 0\n"
             "  br i1 %c, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "", "a way that depends on what may be unset is"},
        Said{"PartNotSet",
             "define i1 @f(i64 %n) {\nentry:\n"
             "  %x = alloca [4 x i32], align 4\n"
             "  store i32 1, ptr %x, align 4\n  %some = and i64 %n, 3\n"
             "  %p = getelementptr i32, ptr %x, i64 %some\n"
             "  %a = load i32, ptr %p, align 4\n  %c = icmp eq i32 %a, 0\n"
             "  br i1 %c, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "", "a way that depends on what may be unset is"},
        Said{"PartNotSetAfterALoop",
             "define i1 @f(i32 %n) {\nentry:\n"
             "  %x = alloca [4 x i32], align 4\n  call void @takes(ptr %x)\n"
             "  %y = alloca i32, align 4\n  %other_y = select i1 true, ptr %y, "
             "ptr %x\n  br label %loop\nloop:\n"
             "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
             "  %more = icmp ult i32 %i, %n\n"
             "  br i1 %more, label %turn, label %end\nturn:\n"
             "  %next = add i32 %i, 1\n  br label %loop\nend:\n"
             "  %a = load i32, ptr %other_y, align 4\n"
             "  %c = icmp eq i32 %a, 0\n"
             "  br i1 %c, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "", "a way that depends on what may be unset is"},
        Said{"PartNotSetOfVariables", kParts, "",
             "a way that depends on what may be unset is"},
        Said{"BesidesTheMemoryOfACaller",
             "define i1 @f(i64 %n, ptr %p) {\nentry:\n"
             "  %x = alloca [4 x i32], align 4\n"
             "  %y = alloca i32, align 4\n"
             "  %one_of = select i1 true, ptr %x, ptr %y\n"
             "  %some = and i64 %n, 3\n"
             "  %p_at = getelementptr i32, ptr %p, i64 %some\n"
             "  %x_at = getelementptr i32, ptr %one_of, i64 %some\n"
             "  %a = load i32, ptr %p_at, align 4\n"
             "  %b = load i32, ptr %x_at, align 4\n"
             "  %c = icmp eq i32 %a, %b\n"
             "  br i1 %c, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "a way that depends on what nothing set"},
        Said{"GivenToTheMemoryOfACaller",
             "define i1 @f(i64 %n, ptr %p) {\nentry:\n"
             "  %x = alloca i32, align 4\n"
             "  %a = load i32, ptr %x, align 4\n  %b = xor i32 %a, 1\n"
             "  store i32 %b, ptr %p, align 4\n"
             "  %p_at = getelementptr i32, ptr %p, i64 %n\n"
             "  %c = load i32, ptr %p_at, align 4\n"
             "  %d = icmp eq i32 %c, 0\n"
             "  br i1 %d, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "", "a way that depends on what may be unset is"},
        Said{"GivenToTheMemoryOfACallerBeforeALoop",
             "define i1 @f(i32 %n, ptr %p) {\nentry:\n"
             "  %x = alloca i32, align 4\n"
             "  %a = load i32, ptr %x, align 4\n  %b = xor i32 %a, 1\n"
             "  store i32 %b, ptr %p, align 4\n  br label %loop\nloop:\n"
             "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
             "  %more = icmp ult i32 %i, %n\n"
             "  br i1 %more, label %turn, label %end\nturn:\n"
             "  %next = add i32 %i, 1\n  br label %loop\nend:\n"
             "  %c = load i32, ptr %p, align 4\n  %d = icmp eq i32 %c, 0\n"
             "  br i1 %d, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "", "a way that depends on what may be unset is"},
        Said{"SetInSomeTurns",
             "define i1 @f(i32 %n) {\nentry:\n  %x = alloca i32, align 4\n"
             "  br label %loop\nloop:\n"
             "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
             "  %more = icmp ult i32 %i, %n\n"
             "  br i1 %more, label %turn, label %end\nturn:\n"
             "  store i32 %i, ptr %x, align 4\n"
             "  %next = add i32 %i, 1\n  br label %loop\nend:\n"
             "  %a = load i32, ptr %x, align 4\n  %c = icmp eq i32 %a, 0\n"
             "  br i1 %c, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "", "a way that depends on what may be unset is"},
        Said{"CopyOfWhatIsGone",
             "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
             "define ptr @g() {\nentry:\n  %x = alloca i32, align 4\n"
             "  store i32 1, ptr %x, align 4\n  ret ptr %x\n}\n"
             "define i1 @f() {\nentry:\n  %b = alloca i32, align 4\n"
             "  %p = call ptr @g()\n"
             "  call void @llvm.memcpy.p0.p0.i64(ptr align 4 %b, "
             "ptr align 4 %p, i64 4, i1 false)\n  ret i1 true\n}\n",
             "which is gone"},
        Said{"CopyNotSet",
             "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
             "define i1 @f(i64 %n, i1 %a) {\nentry:\n"
             "  %x = alloca [4 x i32], align 4\n"
             "  %y = alloca [4 x i32], align 4\n"
             "  %one_of = select i1 %a, ptr %x, ptr %y\n"
             "  store i32 1, ptr %x, align 4\n"
             "  call void @llvm.memcpy.p0.p0.i64(ptr align 4 %y, "
             "ptr align 4 %x, i64 16, i1 false)\n"
             "  store i32 2, ptr %x, align 4\n  %some = and i64 %n, 3\n"
             "  %p = getelementptr i32, ptr %y, i64 %some\n"
             "  %q = getelementptr i32, ptr %x, i64 %some\n"
             "  %b = load i32, ptr %p, align 4\n"
             "  %c = load i32, ptr %q, align 4\n  %d = icmp eq i32 %b, %c\n"
             "  br i1 %d, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "", "a way that depends on what may be unset is"},
        Said{"CopyOfAnUnknownPart",
             "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
             "define i1 @f(i64 %n, ptr %p) {\nentry:\n"
             "  %x = alloca [4 x i32], align 4\n"
             "  %y = alloca [4 x i32], align 4\n"
             "  call void @takes(ptr %x)\n  call void @takes(ptr %y)\n"
             "  %some = and i64 %n, 1\n"
             "  %p_size = and i64 %n, 7\n"
             "  %x_at = getelementptr i32, ptr %x, i64 %some\n"
             "  %y_at = getelementptr i32, ptr %y, i64 %some\n"
             "  %w = alloca i32, align 4\n"
             "  %unset = load i32, ptr %w, align 4\n"
             "  store i32 %unset, ptr %x_at, align 4\n"
             "  call void @llvm.memcpy.p0.p0.i64(ptr align 4 %y_at, "
             "ptr align 4 %x_at, i64 8, i1 false)\n"
             "  call void @llvm.memcpy.p0.p0.i64(ptr align 4 %y, "
             "ptr align 4 %p, i64 %p_size, i1 false)\n"
             "  %z = getelementptr i32, ptr %y, i64 %some\n"
             "  br label %loop\nloop:\n"
             "  %i = phi i64 [ 0, %entry ], [ %next, %loop ]\n"
             "  %next = add i64 %i, 1\n  %more = icmp ult i64 %next, %n\n"
             "  br i1 %more, label %loop, label %end\nend:\n"
             "  %b = load i32, ptr %y, align 4\n  %c = icmp eq i32 %b, 0\n"
             "  br i1 %c, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "", "a way that depends on what may be unset is"},
        // The pointer %p may be to %v, as others know that address.
        Said{"SetByAnotherPointer",
             "define i1 @f(ptr %given, i64 %n) {\nentry:\n"
             "  %v = alloca i32, align 4\n  %x = alloca i32, align 4\n"
             "  call void @takes(ptr %v)\n"
             "  %p = load ptr, ptr %given, align 8\n"
             "  %a = load i32, ptr %x, align 4\n"
             "  store i32 1, ptr %v, align 4\n"
             "  store i32 %a, ptr %p, align 4\n"
             "  %b = load i32, ptr %v, align 4\n  %c = icmp eq i32 %b, 0\n"
             "  br i1 %c, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "", "a way that depends on what may be unset is"},
        Said{"ReadByAnotherPointer",
             "define i1 @f(ptr %given, i64 %n) {\nentry:\n"
             "  %v = alloca i32, align 4\n  %x = alloca i32, align 4\n"
             "  call void @takes(ptr %v)\n"
             "  %p = load ptr, ptr %given, align 8\n"
             "  %a = load i32, ptr %x, align 4\n"
             "  store i32 %a, ptr %v, align 4\n"
             "  %b = load i32, ptr %p, align 4\n  %c = icmp eq i32 %b, 0\n"
             "  br i1 %c, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "", "a way that depends on what may be unset is"},
        Said{"CopiedByAnotherPointerBeforeALoop",
             "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
             "define i1 @f(ptr %given, i64 %n) {\nentry:\n"
             "  %v = alloca [4 x i32], align 4\n  %x = alloca i32, align 4\n"
             "  call void @takes(ptr %v)\n"
             "  %p = load ptr, ptr %given, align 8\n"
             "  %a = load i32, ptr %x, align 4\n"
             "  %y = alloca [4 x i32], align 4\n"
             "  call void @takes(ptr %y)\n  %size = and i64 %n, 15\n"
             "  store i32 %a, ptr %v, align 4\n"
             "  store i32 3, ptr %p, align 4\n"
             "  call void @llvm.memcpy.p0.p0.i64(ptr align 4 %y, "
             "ptr align 4 %p, i64 %size, i1 false)\n"
             "  store i32 1, ptr %v, align 4\n"
             "  br label %loop\nloop:\n"
             "  %i = phi i64 [ 0, %entry ], [ %next, %loop ]\n"
             "  %next = add i64 %i, 1\n  %more = icmp ult i64 %next, %n\n"
             "  br i1 %more, label %loop, label %end\nend:\n"
             "  %b = load i32, ptr %y, align 4\n  %c = icmp eq i32 %b, 0\n"
             "  br i1 %c, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "", "a way that depends on what may be unset is"},
        Said{"AddressAtNoMultiple",
             "define i1 @f() {\nentry:\n  %x = alloca [8 x i8], align 2\n"
             "  %y = alloca ptr, align 8\n  call void @takes(ptr %x)\n"
             "  store ptr %x, ptr %y, align 8\n"
             "  %a = load ptr, ptr %y, align 8, !align !0\n"
             "  ret i1 true\n}\n!0 = !{i64 4}\n",
             "a multiple"},
        Said{"NumberAtNoMultiple",
             "define i1 @f(ptr %p) {\nentry:\n"
             "  %a = load ptr, ptr %p, align 8, !align !0\n"
             "  ret i1 true\n}\n!0 = !{i64 4}\n",
             "a multiple"},
        Said{"LocalThatEnded",
             "define i1 @f() {\nentry:\n  %x = alloca i32, align 4\n"
             "  call void @llvm.lifetime.start.p0(ptr %x)\n"
             "  store i32 3, ptr %x, align 4\n"
             "  call void @llvm.lifetime.end.p0(ptr %x)\n"
             "  %a = load i32, ptr %x, align 4\n  %c = icmp eq i32 %a, 0\n"
             "  br i1 %c, label %one, label %other\n"
             "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
             "a way that depends on what nothing set"},
        Said{"ConstantAtAMultiple",
             "@table = internal constant [2 x i32] [i32 1, i32 1], align 4\n"
             "define i1 @f() {\nentry:\n"
             "  %a = load i32, ptr @table, align 4\n"
             "  %c = icmp eq i32 %a, 1\n  ret i1 %c\n}\n",
             "", "a read of 4 bytes at a multiple of 4 is"},
        Said{"OfAFunctionThatReturned",
             "define ptr @g() {\nentry:\n  %x = alloca i32, align 4\n"
             "  store i32 1, ptr %x, align 4\n  ret ptr %x\n}\n"
             "define i1 @f() {\nentry:\n  %p = call ptr @g()\n"
             "  %a = load i32, ptr %p, align 4\n  ret i1 true\n}\n",
             "which is gone"},
        Said{"OfABlockThatEnded",
             "define i1 @f() {\nentry:\n  %x = alloca i32, align 4\n"
             "  call void @llvm.lifetime.start.p0(ptr %x)\n"
             "  call void @takes(ptr %x)\n"
             "  call void @llvm.lifetime.end.p0(ptr %x)\n"
             "  store i32 3, ptr %x, align 4\n  ret i1 true\n}\n",
             "which is gone"},
        Said{"OfABlockThatEndedInALoop",
             "define i1 @f(i32 %n) {\nentry:\n  %x = alloca i32, align 4\n"
             "  br label %loop\nloop:\n"
             "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
             "  %more = icmp ult i32 %i, %n\n"
             "  br i1 %more, label %turn, label %end\nturn:\n"
             "  call void @llvm.lifetime.start.p0(ptr %x)\n"
             "  call void @takes(ptr %x)\n"
             "  call void @llvm.lifetime.end.p0(ptr %x)\n"
             "  %next = add i32 %i, 1\n  br label %loop\n"
             "end:\n  store i32 3, ptr %x, align 4\n  ret i1 true\n}\n",
             "which is gone"},
        Said{"LocalAtNoMultiple",
             "define i1 @f() {\nentry:\n  %x = alloca [8 x i8], align 1\n"
             "  %p = getelementptr i8, ptr %x, i64 1\n"
             "  store i32 7, ptr %p, align 4\n  ret i1 true\n}\n",
             "a write of 4 bytes at a multiple of 4"},
        Said{"VariableAtNoMultiple",
             "define i1 @f() {\nentry:\n  %v = alloca [8 x i8], align 2\n"
             "  call void @takes(ptr %v)\n"
             "  %b = load i32, ptr %v, align 4\n  ret i1 true\n}\n",
             "a read of 4 bytes at a multiple of 4"},
        // The two have the same name, depth and size.
        Said{"AlignedInAnother",
             "define void @one(i1 %c) {\nentry:\n"
             "  %v = alloca [8 x i8], align 1\n  call void @takes(ptr %v)\n"
             "  br i1 %c, label %a, label %b\na:\n  ret void\nb:\n"
             "  store i32 7, ptr %v, align 4\n  ret void\n}\n"
             "define void @two() {\nentry:\n  %v = alloca [8 x i8], align 16\n"
             "  call void @takes(ptr %v)\n  ret void\n}\n"
             "define i1 @f(i1 %c) {\nentry:\n  call void @one(i1 %c)\n"
             "  call void @two()\n  ret i1 true\n}\n",
             "a write of 4 bytes at a multiple of 4"},
        Said{"CallOfNull",
             "define i1 @f() {\nentry:\n  call void null()\n"
             "  ret i1 true\n}\n",
             "a call of a pointer"},
        Said{"CallOfGiven",
             "define i1 @f(ptr %g) {\nentry:\n  call void %g()\n"
             "  ret i1 true\n}\n",
             "", "a call of a pointer is"},
        Said{"MemberPastTheEnd",
             "%struct.big = type { [100 x i32], i32 }\n"
             "define i1 @f() {\nentry:\n  %x = alloca i32, align 4\n"
             "  call void @takes(ptr %x)\n"
             "  %q = getelementptr inbounds %struct.big, ptr %x, i32 0, i32 1\n"
             "  ret i1 true\n}\n",
             "an address in &0:x"},
        Said{"CallOfWhatIsNotRead",
             "define void @odd() {\nentry:\n  what\n}\n"
             "define i1 @f() {\nentry:\n  call void @odd()\n"
             "  ret i1 true\n}\n",
             "calls odd, which can't be read"},
        // takes() may call what it is given, and that may write the member.
        Said{"MayCallWhatIsNotRead",
             "%struct.s = type { i32, i32 }\n"
             "define void @odd() {\nentry:\n  what\n}\n"
             "define i1 @f(ptr %p) {\nentry:\n"
             "  %m = getelementptr inbounds %struct.s, ptr %p, i32 0, i32 1\n"
             "  store i32 1, ptr %m, align 4\n  call void @takes(ptr @odd)\n"
             "  %a = load i32, ptr %m, align 4\n  %c = icmp eq i32 %a, 1\n"
             "  ret i1 %c\n}\n",
             "which may call odd, which can't be read", "", "field struct.s 1"},
        Said{"MayCallWhatCallsWhatIsNotRead",
             "%struct.s = type { i32, i32 }\n"
             "define void @odd() {\nentry:\n  what\n}\n"
             "define void @mid() {\nentry:\n  call void @takes(ptr null)\n"
             "  call void @odd()\n  call void @odd()\n  ret void\n}\n"
             "define i1 @f(ptr %p) {\nentry:\n"
             "  %m = getelementptr inbounds %struct.s, ptr %p, i32 0, i32 1\n"
             "  store i32 1, ptr %m, align 4\n  call void @takes(ptr @mid)\n"
             "  %a = load i32, ptr %m, align 4\n  %c = icmp eq i32 %a, 1\n"
             "  ret i1 %c\n}\n",
             "which may call odd, which can't be read", "", "field struct.s 1"},
        // Nothing that is called through a pointer calls it here.
        Said{"CallOfWhatIsNotReadBesideAMember",
             "%struct.s = type { i32, i32 }\n"
             "define void @odd() {\nentry:\n  what\n}\n"
             "define i1 @f(ptr %p) {\nentry:\n"
             "  %m = getelementptr inbounds %struct.s, ptr %p, i32 0, i32 1\n"
             "  store i32 1, ptr %m, align 4\n"
             "  call void @takes(ptr null)\n  call void @odd()\n"
             "  ret i1 true\n}\n",
             "calls odd, which can't be read", "", "field struct.s 1"}),
    [](const auto &each) { return std::string(each.param.name); });

// Such as what copies a string: how much it writes is no number.
std::string CopiesAString() {
  return Around(
      "  %v = alloca [16 x i8], align 8\n  %w = alloca [16 x i8], align 8\n"
      "  call void @takes(ptr %v)\n  call void @takes(ptr %w)\n"
      "  store i64 7, ptr %w, align 8\n"
      "  %low = and i64 %n, 3\n  %size = add i64 %low, 8\n"
      "  call void @llvm.memcpy.p0.p0.i64(ptr %v, ptr %w, i64 %size, "
      "i1 false)\n"
      "  %high = getelementptr i8, ptr %v, i64 8\n"
      "  call void @llvm.memset.p0.i64(ptr %high, i8 0, i64 %low, i1 false)\n"
      "  call void @llvm.memcpy.p0.p0.i64(ptr %high, ptr %p, i64 %low, "
      "i1 false)\n"
      "  %b = load i64, ptr %v, align 8\n"
      "  %middle = getelementptr i8, ptr %v, i64 4\n"
      "  %of_both = load i64, ptr %middle, align 1\n",
      "", "  %c = icmp eq i64 %b, 7\n");
}

TEST(PropertyTest, ALoadPassesWhatIsWrittenElsewhere) {
  ASSERT_OK_AND_ASSIGN(Report report, ProveText(CopiesAString(), "true f"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
}

// The member of an element that a caller has is in no variable, though the loop
// made its number.
TEST(PropertyTest, ACopyOfAStructIsWhereTheStructIs) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText("%struct.line = type { ptr, i64 }\n"
                "declare void @takes(ptr)\n"
                "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
                "define i1 @f(ptr %lines, i64 %n) {\nentry:\n"
                "  %v = alloca %struct.line, align 8\n"
                "  %unset = alloca i64, align 8\n"
                "  br label %loop\nloop:\n"
                "  %i = phi i64 [ 0, %entry ], [ %next, %turn ]\n"
                "  %next = add i64 %i, 1\n"
                "  %p = getelementptr %struct.line, ptr %lines, i64 %i\n"
                "  call void @llvm.memcpy.p0.p0.i64(ptr align 8 %v, "
                "ptr align 8 %p, i64 16, i1 false)\n"
                "  %size = getelementptr %struct.line, ptr %v, i32 0, i32 1\n"
                "  %a = load i64, ptr %size, align 8\n"
                "  %more = icmp ult i64 %a, %n\n"
                "  br i1 %more, label %turn, label %end\nturn:\n"
                "  br label %loop\nend:\n  call void @takes(ptr %unset)\n"
                "  ret i1 true\n}\n",
                "true f"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  EXPECT_THAT(AssumedOf(report), Not(Contains(HasSubstr("may be unset"))));
}

// The planted mistakes ask no more than whether there is a failure.
TEST(PropertyTest, OneFailureIsEnoughWhereNoMoreAreWanted) {
  std::string program = Program(
      "  %b = add nsw i64 %a, 9\n"
      "  %c = add nuw i64 %a, 9\n");
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("true f"));
  for (bool all : {true, false}) {
    Solver solver(Z3_PATH);
    ASSERT_OK_AND_ASSIGN(Report report,
                         Prove(program, spec, solver, {.all_failures = all}));
    ASSERT_THAT(report.functions, SizeIs(1));
    EXPECT_THAT(report.functions[0].failures, SizeIs(all ? 2 : 1));
  }
}

TEST(PropertyTest, AWayAgainstWhatIsKnownIsNone) {
  // `either` is true where `none` is, so `never` is no way on.
  ASSERT_OK_AND_ASSIGN(Report report,
                       ProveText("define i1 @f(i64 %a, i64 %b) {\nentry:\n"
                                 "  %none = icmp eq i64 %a, 0\n"
                                 "  %small = icmp ult i64 %b, 3\n"
                                 "  br i1 %none, label %first, label %end\n"
                                 "first:\n"
                                 "  %either = or i1 %none, %small\n"
                                 "  br i1 %either, label %end, label %never\n"
                                 "never:\n  ret i1 false\n"
                                 "end:\n  ret i1 true\n}\n",
                                 "true f"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
}

// Has no answer to the question after the first, which is asked twice.
class LateSolver : public Solver {
 public:
  LateSolver() : Solver(Z3_PATH) {}
  absl::StatusOr<Answer> Ask(const std::string &question,
                             Effort effort) override {
    int before = asked_++;
    if (before == 1 || before == 2) return Answer::kUnknown;
    return Solver::Ask(question, effort);
  }

 private:
  int asked_ = 0;
};

// Has no answer to what it is asked with little effort.
class SlowSolver : public Solver {
 public:
  SlowSolver() : Solver(Z3_PATH) {}
  absl::StatusOr<Answer> Ask(const std::string &question,
                             Effort effort) override {
    if (effort == Effort::kShort) return Answer::kUnknown;
    return Solver::Ask(question, effort);
  }
};

TEST(PropertyTest, AWayToFalseIsAskedOfWithMoreEffort) {
  std::string program =
      "define i1 @f(i64 %a) {\nentry:\n"
      "  %small = icmp ult i64 %a, 3\n"
      "  br i1 %small, label %more, label %end\n"
      "more:\n"
      "  %large = icmp ugt i64 %a, 5\n"
      "  br i1 %large, label %never, label %end\n"
      "never:\n  ret i1 false\n"
      "end:\n  ret i1 true\n}\n";
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("true f"));
  SlowSolver solver;
  ASSERT_OK_AND_ASSIGN(Report report, Prove(program, spec, solver, {}));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
}

// What `@second` does with a struct that it is given a copy of, and what may be
// said of it after the call.
struct Copied {
  std::string_view set;    // how the caller sets the second number, or nothing
  std::string_view claim;  // of what is returned, and of what the caller has
  std::string_view failure;  // none if it is proven
  std::string_view type = "{ i64, i64 }";
};

class CopiedTest : public testing::TestWithParam<Copied> {};

// The function changes its own, and the caller still has the old one.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(CopiedTest, ACopyIsOfTheFunctionThatIsGivenIt) {
  auto [set, claim, failure, type] = GetParam();
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(
          absl::StrCat(
              "%struct.pair = type ", type,
              "\n"
              "define i64 @second(ptr byval(%struct.pair) align 8 %p, ptr %q) "
              "{\nentry:\n  %at = getelementptr inbounds i8, ptr %p, i64 8\n"
              "  %n = load i64, ptr %at, align 8\n"
              "  store i64 5, ptr %p, align 8\n  ret i64 %n\n}\n"
              "define i1 @f() {\nentry:\n  %a = alloca { i64, i64 }, align 8\n"
              "  store i64 1, ptr %a, align 8\n"
              "  %at = getelementptr inbounds i8, ptr %a, i64 8\n",
              set,
              "  %n = call i64 @second(ptr byval(%struct.pair) align 8 %a, "
              "ptr %a)\n  %m = load i64, ptr %a, align 8\n  %is = icmp eq i64 ",
              claim, "\n  ret i1 %is\n}\n"),
          "true f"));
  if (failure.empty()) {
    EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  } else {
    EXPECT_THAT(FailuresOf(report), HasSubstr(failure));
  }
}

constexpr std::string_view kSetsTwo = "  store i64 2, ptr %at, align 8\n";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, CopiedTest,
    testing::Values(Copied{kSetsTwo, "%n, 2", ""},
                    Copied{kSetsTwo, "%m, 1", ""},
                    // How large it is, and so what a copy is of, is not said.
                    Copied{kSetsTwo, "%n, 2", "which is given a copy",
                           "opaque"},
                    Copied{kSetsTwo, "%n, 1", "the results differ"},
                    Copied{kSetsTwo, "%m, 5", "the results differ"},
                    Copied{"", "%n, 2", "depends on what nothing set"}));

// As clang has it of one in a namespace.
TEST(PropertyTest, AStructWithANameInQuotesIsCopied) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText("%\"struct.a::pair\" = type { i64, i64 }\n"
                "define i64 @first(ptr byval(%\"struct.a::pair\") align 8 %p) "
                "{\nentry:\n  %n = load i64, ptr %p, align 8\n"
                "  ret i64 %n\n}\n"
                "define i1 @f(ptr nonnull align 8 dereferenceable(16) %a) {\n"
                "entry:\n  store i64 1, ptr %a, align 8\n"
                "  %n = call i64 @first(ptr byval(%\"struct.a::pair\") "
                "align 8 %a)\n"
                "  %is = icmp eq i64 %n, 1\n  ret i1 %is\n}\n",
                "true f"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  // How large it is, is known by its name.
  EXPECT_THAT(report.pairs(), ElementsAreArray({"given f"}));
}

// Of what has no name in the function each is read, too.
TEST(PropertyTest, EachStructIsCopiedWhole) {
  auto gives = [](std::string_view first, std::string_view second) {
    return ProveText(
        absl::StrCat("%struct.pair = type { i64, i64 }\n"
                     "define void @takes(ptr byval(%struct.pair), "
                     "ptr byval(%struct.pair)) {\nentry:\n  ret void\n}\n"
                     "define i1 @f() {\nentry:\n"
                     "  %pair = alloca %struct.pair, align 8\n"
                     "  %small = alloca i64, align 8\n"
                     "  call void @takes(ptr byval(%struct.pair) ",
                     first, ", ptr byval(%struct.pair) ", second,
                     ")\n  ret i1 true\n}\n"),
        "true f");
  };
  ASSERT_OK_AND_ASSIGN(Report report, gives("%pair", "%pair"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  struct Given {
    std::string_view first;
    std::string_view second;
  };
  for (auto [first, second] : {Given{.first = "%small", .second = "%pair"},
                               Given{.first = "%pair", .second = "%small"}}) {
    ASSERT_OK_AND_ASSIGN(report, gives(first, second));
    EXPECT_THAT(FailuresOf(report), HasSubstr("in &0:small")) << first;
  }
  ASSERT_OK_AND_ASSIGN(report, gives("null", "%pair"));
  EXPECT_THAT(FailuresOf(report), HasSubstr("at a constant address"));
}

TEST(PropertyTest, NothingIsProvenOfWhatCannotBe) {
  std::string program =
      "define i1 @is_small(i64 %a) {\nentry:\n"
      "  %small = icmp ult i64 %a, 3\n  ret i1 %small\n}\n"
      "define i1 @is_large(i64 %a) {\nentry:\n"
      "  %large = icmp ugt i64 %a, 5\n  ret i1 %large\n}\n"
      "define i1 @is_not_three(i64 %a) {\nentry:\n"
      "  %other = icmp ne i64 %a, 3\n  ret i1 %other\n}\n"
      "define i1 @f(i64 %a) {\nentry:\n"
      "  %same = icmp ne i64 %a, 3\n  ret i1 %same\n}\n";
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(program,
                "true f\nrequires f is_small\nrequires f is_not_three"));
  EXPECT_TRUE(report.same());
  ASSERT_OK_AND_ASSIGN(
      report,
      ProveText(program, "true f\nrequires f is_small\nrequires f is_large"));
  EXPECT_THAT(FailuresOf(report),
              HasSubstr("what is assumed can't all be true"));
}

// A property has many of them, and each would be gone to its end: there is
// nothing to ask of what comes on `other`.
TEST(PropertyTest, AWayThatNothingGoesIsLeftWhereItBegins) {
  constexpr std::string_view kNothing = "br label %end";
  constexpr std::string_view kMore =
      "%small = icmp ult i64 %b, 7\n  br i1 %small, label %one, label %end\n"
      "one:\n  %less_still = icmp ult i64 %b, 5\n"
      "  br i1 %less_still, label %two, label %end\ntwo:\n  br label %end";
  auto program = [](std::string_view goes_on, std::string_view other) {
    return absl::StrCat(
        "define i1 @f(i64 %a, i64 %b) {\nentry:\n"
        "  %next = add i64 %a, 1\n  %less = icmp ult i64 %a, %b\n"
        "  br i1 %less, label %more, label %end\nmore:\n  %is = icmp ",
        goes_on, "\n  br i1 %is, label %end, label %other\nother:\n  ", other,
        "\nend:\n  ret i1 true\n}\n");
  };
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("true f"));
  auto questions = [&](std::string_view goes_on,
                       std::string_view other) -> absl::StatusOr<int> {
    Solver solver(Z3_PATH);
    ASSIGN_OR_RETURN(Report report,
                     Prove(program(goes_on, other), spec, solver, {}));
    EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
    return solver.questions();
  };
  ASSERT_OK_AND_ASSIGN(int none, questions("ule i64 %next, %b", kNothing));
  EXPECT_THAT(questions("ule i64 %next, %b", kMore), IsOkAndHolds(none));
  // Some go here, and some do not.
  ASSERT_OK_AND_ASSIGN(none, questions("ult i64 %next, %b", kNothing));
  EXPECT_THAT(questions("ult i64 %next, %b", kMore), IsOkAndHolds(Gt(none)));
  // That nobody knows whether something goes here is no reason to leave it.
  NoSolver solver;
  for (bool is_wrong : {false, true}) {
    ASSERT_OK_AND_ASSIGN(Report report,
                         Prove(program("ule i64 %next, %b",
                                       is_wrong ? "ret i1 false" : kNothing),
                               spec, solver, {}));
    EXPECT_THAT(FailuresOf(report),
                is_wrong ? testing::Matcher<std::string>(
                               HasSubstr("the results differ"))
                         : testing::Matcher<std::string>(Not(HasSubstr(":"))));
  }
}

// Counts the facts of the question that has the most.
class CountingSolver : public Solver {
 public:
  CountingSolver() : Solver(Z3_PATH) {}
  absl::StatusOr<Answer> Ask(const std::string &question,
                             Effort effort) override {
    std::vector<std::string_view> parts = absl::StrSplit(question, "(assert ");
    most_ = std::max(most_, parts.size());
    return Solver::Ask(question, effort);
  }
  size_t most() const { return most_; }

 private:
  size_t most_ = 0;
};

// What took the solver a question at a branch may be what a later one, which
// is too hard by the other facts, needs.
TEST(PropertyTest, WhatIsProvenAtABranchIsAFactAfterIt) {
  // Of the questions after a branch on `third`, where two facts are known.
  auto facts = [](std::string_view third) -> absl::StatusOr<size_t> {
    ASSIGN_OR_RETURN(Spec spec, ParseSpec("true f"));
    CountingSolver solver;
    ASSIGN_OR_RETURN(
        Report report,
        Prove(absl::StrCat(
                  "define i1 @f(i64 %a, i64 %b, i64 %c, i64 %d) {\nentry:\n"
                  "  %first = icmp ult i64 %a, %b\n"
                  "  br i1 %first, label %more, label %end\nmore:\n"
                  "  %second = icmp ult i64 %b, %c\n"
                  "  br i1 %second, label %asks, label %end\nasks:\n"
                  "  %third = icmp ult i64 ",
                  third,
                  "\n  br i1 %third, label %last, label %end\nlast:\n"
                  "  %claim = icmp ult i64 %a, %d\n  ret i1 %claim\n"
                  "end:\n  ret i1 true\n}\n"),
              spec, solver, {}));
    EXPECT_THAT(FailuresOf(report), HasSubstr("the results differ"));
    return solver.most();
  };
  // One that nobody knows is a fact on the way where it holds.
  ASSERT_OK_AND_ASSIGN(size_t all, facts("%c, 9"));
  EXPECT_THAT(facts("%a, %c"), IsOkAndHolds(all));
}

// Where `%a` and `%b` are known, or one of them is, `claim` of them is what the
// way goes on by.
struct Joined {
  std::string_view a;  // "true", "false" or nothing
  std::string_view b;
  std::string_view claim;
  bool is_so = false;
};

class JoinedTest : public testing::TestWithParam<Joined> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(JoinedTest, IsKnownByItsPartsWithoutTheSolver) {
  auto [a, b, claim, is_so] = GetParam();
  auto goes = [](std::string_view name, std::string_view value) {
    if (value.empty()) return absl::StrCat("  br label %with_", name, "\n");
    return absl::StrCat("  %is_", name, " = icmp eq i1 %", name, ", ", value,
                        "\n  br i1 %is_", name, ", label %with_", name,
                        ", label %end\n");
  };
  std::string program = absl::StrCat(
      "define i1 @f(i1 %a, i1 %b) {\nentry:\n", goes("a", a), "with_a:\n",
      goes("b", b), "with_b:\n", claim,
      "  br i1 %is, label %end, label %never\nnever:\n  ret i1 false\n"
      "end:\n  ret i1 true\n}\n");
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("true f"));
  NoSolver none;
  Solver solver(Z3_PATH);
  ASSERT_OK_AND_ASSIGN(Report report, is_so ? Prove(program, spec, none, {})
                                            : Prove(program, spec, solver, {}));
  if (is_so) {
    EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  } else {
    EXPECT_THAT(FailuresOf(report), HasSubstr("the results differ"));
  }
}

constexpr std::string_view kBoth = "  %is = and i1 %a, %b\n";
constexpr std::string_view kEither = "  %is = or i1 %a, %b\n";
constexpr std::string_view kNotBoth =
    "  %both = and i1 %a, %b\n  %is = xor i1 %both, true\n";
constexpr std::string_view kNeither =
    "  %either = or i1 %a, %b\n  %is = xor i1 %either, true\n";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, JoinedTest,
    testing::Values(Joined{"true", "true", kBoth, true},
                    Joined{"false", "", kNotBoth, true},
                    Joined{"", "false", kNotBoth, true},
                    Joined{"true", "", kEither, true},
                    Joined{"", "true", kEither, true},
                    Joined{"false", "false", kNeither, true},
                    Joined{"true", "", kBoth}, Joined{"", "true", kBoth},
                    Joined{"true", "", kNotBoth}, Joined{"false", "", kEither},
                    Joined{"", "false", kEither},
                    Joined{"false", "", kNeither}));

// Finds what holds, and has no answer to what does not.
class ProofsOnlySolver : public Solver {
 public:
  ProofsOnlySolver() : Solver(Z3_PATH) {}
  absl::StatusOr<Answer> Ask(const std::string &question,
                             Effort effort) override {
    ASSIGN_OR_RETURN(Answer answer, Solver::Ask(question, effort));
    return answer == Answer::kHolds ? answer : Answer::kUnknown;
  }
};

// A property of `@f` that is false, and what the report says of it.
struct Judged {
  std::string_view spec;
  std::string_view body;  // of @f
  std::string_view failure;
};

class JudgedTest : public testing::TestWithParam<Judged> {};

// Else a planted mistake that no solver judges looks as if it were found.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(JudgedTest, AFailureSaysWhetherTheSolverHadAnAnswer) {
  std::string program = absl::StrCat(
      "define void @takes(i64 %a) {\nentry:\n  ret void\n}\n"
      "define i1 @is_small(i64 %a) {\nentry:\n"
      "  %small = icmp ult i64 %a, 3\n  ret i1 %small\n}\n"
      "define i1 @never(i64 %a) {\nentry:\n  ret i1 false\n}\n"
      "declare void @crucible_assume(i8, ptr, i32)\n"
      "define void @says_no() {\nentry:\n"
      "  call void @crucible_assume(i8 0, ptr null, i32 0)\n  ret void\n}\n"
      "define i1 @f(i64 %a) {\nentry:\n",
      GetParam().body, "}\n");
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec(GetParam().spec));
  constexpr std::string_view kNoAnswer = "(the solver has no answer)";
  ProofsOnlySolver none;
  ASSERT_OK_AND_ASSIGN(Report report, Prove(program, spec, none, {}));
  EXPECT_THAT(FailuresOf(report),
              AllOf(HasSubstr(GetParam().failure), HasSubstr(kNoAnswer)));
  Solver real(Z3_PATH);
  ASSERT_OK_AND_ASSIGN(report, Prove(program, spec, real, {}));
  EXPECT_THAT(FailuresOf(report),
              AllOf(HasSubstr(GetParam().failure), Not(HasSubstr(kNoAnswer))));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, JudgedTest,
    testing::Values(Judged{"true f", "  %c = icmp ult i64 %a, 3\n  ret i1 %c\n",
                           "the results differ"},
                    Judged{"true f", "  %b = udiv i64 1, %a\n  ret i1 true\n",
                           "may be undefined"},
                    Judged{"true f\ntrusted takes\nrequires takes is_small",
                           "  call void @takes(i64 %a)\n  ret i1 true\n",
                           "takes is not called as the specification says"},
                    Judged{"true f\nholds f is_small again",
                           "  br label %again\nagain:\n"
                           "  %n = phi i64 [ 0, %entry ], [ %m, %again ]\n"
                           "  %m = add i64 %n, 1\n  %end = icmp eq i64 %n, %a\n"
                           "  br i1 %end, label %done, label %again\n"
                           "done:\n  ret i1 true\n",
                           "is_small does not hold"},
                    // Whether anything comes to the call is asked, too.
                    Judged{"true f\ntrusted takes never",
                           "  %c = icmp ult i64 %a, 3\n"
                           "  br i1 %c, label %calls, label %end\ncalls:\n"
                           "  call void @takes(i64 %a)\n  br label %end\n"
                           "end:\n  ret i1 true\n",
                           "what is trusted of takes can't all be true"},
                    Judged{"true f\nstand_in says_no",
                           "  %c = icmp ult i64 %a, 3\n"
                           "  br i1 %c, label %calls, label %end\ncalls:\n"
                           "  call void @says_no()\n  br label %end\n"
                           "end:\n  ret i1 true\n",
                           "what a stand-in assumes can't be true"}));

// Has no answer to what is of `%b`, too, and breaks after `left` questions.
class DistractedSolver : public Solver {
 public:
  explicit DistractedSolver(int left) : Solver(Z3_PATH), left_(left) {}
  absl::StatusOr<Answer> Ask(const std::string &question,
                             Effort effort) override {
    if (left_-- <= 0) return InternalErrorBuilder() << "no solver";
    if (absl::StrContains(question, "; b!")) return Answer::kUnknown;
    return Solver::Ask(question, effort);
  }

 private:
  int left_;
};

// Where `%a ^ 5` is less than 8 and less than `%b`, whose square is 9.
absl::StatusOr<Report> ProveBesideOther(
    std::string_view claim, int left = std::numeric_limits<int>::max()) {
  std::string program = absl::StrCat(
      "define i1 @f(i64 %a, i64 %b) {\nentry:\n  %x = xor i64 %a, 5\n"
      "  %small = icmp ult i64 %x, 8\n  %square = mul i64 %b, %b\n"
      "  %nine = icmp eq i64 %square, 9\n  %less = icmp ult i64 %x, %b\n"
      "  br i1 %small, label %first, label %end\nfirst:\n"
      "  br i1 %nine, label %second, label %end\nsecond:\n"
      "  br i1 %less, label %third, label %end\nthird:\n"
      "  %y = xor i64 %a, 1\n  %claim = icmp ",
      claim, "\n  ret i1 %claim\nend:\n  ret i1 true\n}\n");
  ASSIGN_OR_RETURN(Spec spec, ParseSpec("true f"));
  DistractedSolver solver(left);
  return Prove(program, spec, solver, {});
}

TEST(PropertyTest, FactsOnOtherThingsKeepNothingFromAProof) {
  ASSERT_OK_AND_ASSIGN(Report report, ProveBesideOther("ult i64 %y, 8"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  // One that is false, and one that the facts on `%b` might rule out: that is
  // no case which was found.
  for (std::string_view claim : {"ult i64 %y, 5", "ne i64 %a, 1"}) {
    ASSERT_OK_AND_ASSIGN(report, ProveBesideOther(claim));
    EXPECT_THAT(FailuresOf(report), HasSubstr("(the solver has no answer)"))
        << claim;
  }
  absl::Status status = absl::InternalError("not run");
  for (int left = 0; !status.ok(); ++left) {
    status = ProveBesideOther("ult i64 %y, 8", left).status();
    if (!status.ok()) EXPECT_THAT(absl::StrCat(status), HasSubstr("no solver"));
  }
}

// The two ways differ in what is known of `%c`.
std::string OnTwoWays(std::string_view first, std::string_view second) {
  return absl::StrCat(
      "define i1 @f(i64 %a, i64 %b, i64 %c) {\nentry:\n"
      "  %in = icmp ult i64 %a, %b\n  %next = add i64 %a, 1\n"
      "  br i1 %in, label %fork, label %none\nnone:\n  ret i1 true\nfork:\n"
      "  %less = icmp ult i64 %b, %c\n"
      "  br i1 %less, label %one, label %two\none:\n  ",
      first, "\n  ret i1 %first\ntwo:\n  ", second, "\n  ret i1 %second\n}\n");
}

TEST(PropertyTest, WhatFollowsFromItsOwnFactsIsAskedOnceForAllWays) {
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("true f"));
  auto questions = [&](std::string_view first,
                       std::string_view second) -> absl::StatusOr<int> {
    Solver solver(Z3_PATH);
    ASSIGN_OR_RETURN(Report report,
                     Prove(OnTwoWays(first, second), spec, solver, {}));
    EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
    return solver.questions();
  };
  constexpr std::string_view kFirst = "%first = icmp ule i64 %next, %b";
  ASSERT_OK_AND_ASSIGN(int one, questions(kFirst, "%second = icmp eq i1 1, 1"));
  EXPECT_THAT(questions(kFirst, "%second = icmp ule i64 %next, %b"),
              IsOkAndHolds(one));
  // It takes another number to see this, so all facts are asked for, too.
  EXPECT_THAT(
      questions("%first = icmp ult i64 %next, %c", "%second = icmp eq i1 1, 1"),
      IsOk());
  // Here no fact is known that makes it so.
  Solver solver(Z3_PATH);
  ASSERT_OK_AND_ASSIGN(
      Report report,
      Prove(OnTwoWays(kFirst, "%second = icmp ult i64 %next, %c"), spec, solver,
            {}));
  EXPECT_THAT(FailuresOf(report), AllOf(HasSubstr("the results differ"),
                                        Not(HasSubstr("no answer"))));
}

// Records of a buffer, each of which begins where the one before ends. The
// solver looks for long, bit by bit, whether the last one ends in it.
TEST(PropertyTest, WhereSeveralLengthsEndIsFoundByTheirSum) {
  auto claims = [](std::string_view most,
                   std::string_view end = "  ret i1 %is\n") {
    std::string lengths;
    std::string body =
        "  %in = icmp ule i64 %at0, 1048576\n"
        "  br i1 %in, label %next0, label %none\nnone:\n  ret i1 true\n";
    constexpr int kRecords = 6;
    for (int i = 0; i < kRecords; ++i) {
      absl::StrAppend(&lengths, ", i16 %short", i);
      absl::StrAppend(
          &body, "next", i, ":\n  %left", i, " = sub i64 1048576, %at", i,
          "\n  %length", i, " = zext i16 %short", i, " to i64\n  %fits", i,
          " = icmp ule i64 %length", i, ", %left", i, "\n  %at", i + 1,
          " = add i64 %at", i, ", %length", i, "\n  br i1 %fits", i,
          ", label %next", i + 1, ", label %none\n");
    }
    return absl::StrCat("define i1 @f(i64 %at0", lengths, ") {\nentry:\n", body,
                        "next", kRecords, ":\n  %is = icmp ule i64 %at",
                        kRecords, ", ", most, "\n", end, "}\n");
  };
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("true f"));
  Solver solver(Z3_PATH, /*steps_of_long=*/1);
  ASSERT_OK_AND_ASSIGN(Report report,
                       Prove(claims("1048576"), spec, solver, {}));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  ASSERT_OK_AND_ASSIGN(report, Prove(claims("1048575"), spec, solver, {}));
  EXPECT_THAT(FailuresOf(report), AllOf(HasSubstr("the results differ"),
                                        Not(HasSubstr("no answer"))));
  // Here it has to see that nothing goes the way to false.
  constexpr std::string_view kNever =
      "  br i1 %is, label %none, label %never\nnever:\n  ret i1 false\n";
  ASSERT_OK_AND_ASSIGN(report,
                       Prove(claims("1048576", kNever), spec, solver, {}));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  // Whether something does is asked for long.
  Solver patient(Z3_PATH);
  ASSERT_OK_AND_ASSIGN(report,
                       Prove(claims("1048575", kNever), spec, patient, {}));
  EXPECT_THAT(FailuresOf(report), AllOf(HasSubstr("the results differ"),
                                        Not(HasSubstr("no answer"))));
}

// Else a contradiction that is found later on proves anything.
TEST(PropertyTest, WhatIsAssumedHasToBeKnownToBePossible) {
  constexpr std::string_view kProgram =
      "declare i64 @odd()\n"
      "define i1 @is_small(i64 %a) {\nentry:\n"
      "  %small = icmp ult i64 %a, 3\n  ret i1 %small\n}\n"
      "define i1 @is_large(i64 %a) {\nentry:\n"
      "  %large = icmp ugt i64 %a, 5\n  ret i1 %large\n}\n"
      "define i1 @f(i64 %a) {\nentry:\n  ret i1 false\n}\n"
      "define i1 @g() {\nentry:\n  %a = call i64 @odd()\n"
      "  ret i1 false\n}\n";
  SlowSolver slow;
  NoSolver none;
  for (std::string_view assumes :
       {"true f\nrequires f is_small\nrequires f is_large",
        "true g\ntrusted odd is_small is_large"}) {
    ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec(assumes));
    ASSERT_OK_AND_ASSIGN(Report report, Prove(kProgram, spec, slow, {}));
    EXPECT_THAT(FailuresOf(report), HasSubstr("can't all be true")) << assumes;
    ASSERT_OK_AND_ASSIGN(report, Prove(kProgram, spec, none, {}));
    EXPECT_THAT(FailuresOf(report), HasSubstr("is not known to be possible"))
        << assumes;
  }
}

TEST(PropertyTest, NoOtherIsTriedAfterAFailureWhereNoMoreAreWanted) {
  std::string program =
      "define i1 @a() {\nentry:\n  ret i1 false\n}\n"
      "define i1 @b() {\nentry:\n  ret i1 true\n}\n";
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("true a\ntrue b"));
  for (bool all : {true, false}) {
    Solver solver(Z3_PATH);
    ASSERT_OK_AND_ASSIGN(Report report,
                         Prove(program, spec, solver, {.all_failures = all}));
    ASSERT_THAT(report.functions, SizeIs(2));
    EXPECT_FALSE(report.functions[0].failures.empty());
    // What was not tried is not told as proven.
    EXPECT_EQ(report.functions[1].failures.empty(), all);
  }
}

// Each way through what is required, and each part of a result, on its own.
TEST(PropertyTest, WhatIsRequiredIsOneFactAndAResultIsManyClaims) {
  std::string program =
      "define i1 @is_near_end(i64 %a) {\nentry:\n"
      "  %low = icmp ult i64 %a, 4\n"
      "  br i1 %low, label %yes, label %more\n"
      "more:\n"
      "  %high = icmp ugt i64 %a, 9\n"
      "  br i1 %high, label %yes, label %no\n"
      "yes:\n  ret i1 true\n"
      "no:\n  ret i1 false\n}\n"
      "define i1 @is_odd(i64 %a) {\nentry:\n"
      "  %odd = trunc i64 %a to i1\n  ret i1 %odd\n}\n"
      "define i1 @is_small(i64 %a) {\nentry:\n"
      "  %small = icmp ult i64 %a, 99\n  ret i1 %small\n}\n"
      "define i1 @f(i64 %a) {\nentry:\n"
      "  %odd = trunc i64 %a to i1\n"
      "  %small = icmp ult i64 %a, 99\n"
      "  %both = and i1 %odd, %small\n  ret i1 %both\n}\n";
  // Both facts are known as they are, so the only question is whether they can
  // be true together.
  FailingSolver once(1);
  ASSERT_OK_AND_ASSIGN(
      Spec known, ParseSpec("true f\nrequires f is_odd\nrequires f is_small"));
  ASSERT_OK_AND_ASSIGN(Report report, Prove(program, known, once, {}));
  EXPECT_TRUE(report.same());

  Solver solver(Z3_PATH);
  ASSERT_OK_AND_ASSIGN(
      Spec ways, ParseSpec("true f\nrequires f is_near_end\nrequires f is_odd\n"
                           "requires f is_small"));
  ASSERT_OK_AND_ASSIGN(report, Prove(program, ways, solver, {}));
  EXPECT_TRUE(report.same());
  ASSERT_THAT(report.functions, SizeIs(1));
  EXPECT_EQ(report.functions[0].paths, 1);
}

// What f calls can't be read, may call itself, or stores.
constexpr std::string_view kTrusts = R"(
@shared = global i64 0
define i64 @odd(i64 %a) {
entry:
  what
}
define i64 @again(i64 %a) {
entry:
  %n = load i64, ptr @shared, align 8, !range !1
  %b = call i64 @again(i64 %n)
  ret i64 %b
}
define void @changes(ptr %p) {
entry:
  store i64 2, ptr %p, align 8
  ret void
}
define i1 @more(i64 %a, i64 %result) {
entry:
  %more = icmp ult i64 %a, %result
  ret i1 %more
}
define i1 @is_one(ptr %p) {
entry:
  %n = load i64, ptr %p, align 8
  %one = icmp eq i64 %n, 1
  ret i1 %one
}
define i1 @circular(i64 %a, i64 %result) {
entry:
  %b = call i1 @circular(i64 %a, i64 %result)
  ret i1 %b
}
define i1 @never(i64 %a, i64 %result) {
entry:
  ret i1 false
}
define i1 @f(i64 %a) {
entry:
  %b = call i64 @odd(i64 %a)
  %more = icmp ult i64 %a, %b
  ret i1 %more
}
define i1 @g(i64 %a) {
entry:
  %b = call i64 @again(i64 %a)
  %more = icmp ult i64 %a, %b
  ret i1 %more
}
define i1 @keeps(ptr nonnull align 8 dereferenceable(8) %p) {
entry:
  store i64 1, ptr %p, align 8
  call void @changes(ptr %p)
  %n = load i64, ptr %p, align 8
  %one = icmp eq i64 %n, 1
  ret i1 %one
}
define i1 @comes_to_none(i64 %a) {
entry:
  %square = mul i64 %a, %a
  %low = and i64 %square, 3
  %never = icmp eq i64 %low, 2
  br i1 %never, label %calls, label %end
calls:
  %b = call i64 @odd(i64 %a)
  br label %end
end:
  ret i1 true
}
!1 = !{i64 0, i64 9}
)";

struct Trusted {
  std::string_view spec;
  std::string_view failure;  // none if it is proven
};

class TrustedTest : public testing::TestWithParam<Trusted> {};

// No proof: tried property_test on Prove, but Z3 is another program, which only
// its answers are known of.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(TrustedTest, IsKnownByItsPredicatesAlone) {
  ASSERT_OK_AND_ASSIGN(Report report, ProveText(kTrusts, GetParam().spec));
  if (GetParam().failure.empty()) {
    EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  } else {
    EXPECT_THAT(FailuresOf(report), HasSubstr(GetParam().failure));
  }
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, TrustedTest,
    testing::Values(
        Trusted{"true f", "can't be read"},
        Trusted{"true f\ntrusted odd", "the results differ"},
        Trusted{"true f\ntrusted odd more", ""},
        Trusted{"true f\ntrusted odd more never",
                "what is trusted of odd can't all be true"},
        Trusted{"true f\ntrusted odd circular", "which calls itself"},
        Trusted{"true comes_to_none\ntrusted odd never", ""},
        Trusted{"true f\nnever odd",
                "odd is not called as the specification says"},
        Trusted{"true comes_to_none\nnever odd", ""},
        // Nor does it have to be anywhere that the proof comes to.
        Trusted{"true keeps\ntrusted changes is_one\nnever odd", ""},
        Trusted{"true g\ntrusted again more", ""},
        Trusted{"true keeps\ntrusted changes", "the results differ"},
        Trusted{"true keeps\ntrusted changes is_one", ""}));

// Assembly may give anything and leave anything in the memory, and where it may
// go on in several places, each of them is a way.
struct Assembly {
  std::string_view name;
  std::string_view body;
  bool is_proven = false;
};

class AssemblyTest : public testing::TestWithParam<Assembly> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(AssemblyTest, MayDoAnything) {
  std::string program =
      absl::StrCat("define i1 @f(ptr %p) {\nentry:\n  store i32 1, ptr %p\n",
                   GetParam().body, "}\n!0 = !{!\"rsp\"}\n");
  ASSERT_OK_AND_ASSIGN(Report report, ProveText(program, "true f"));
  EXPECT_EQ(report.same(), GetParam().is_proven) << FailuresOf(report);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, AssemblyTest,
    testing::Values(
        Assembly{"Memory",
                 "  call void asm sideeffect \"\", \"~{memory}\"()\n"
                 "  %a = load i32, ptr %p\n  %c = icmp eq i32 %a, 1\n"
                 "  ret i1 %c\n"},
        Assembly{"Result",
                 "  %a = call i32 asm \"rdtsc\", \"={ax}\"()\n"
                 "  %c = icmp eq i32 %a, 0\n  ret i1 %c\n"},
        Assembly{"Register",
                 "  %a = call i64 @llvm.read_register.i64(metadata !0)\n"
                 "  %c = icmp eq i64 %a, 0\n  ret i1 %c\n"},
        Assembly{"ResultOfAJump",
                 "  %r = callbr i32 asm \"jmp\", \"=r,!i\"() to label %a "
                 "[label %b]\na:\n  %c = icmp eq i32 %r, 0\n  ret i1 %c\n"
                 "b:\n  ret i1 true\n"},
        Assembly{"FirstWay",
                 "  callbr void asm \"jmp\", \"!i\"() to label %a "
                 "[label %b]\na:\n  ret i1 false\n"
                 "b:\n  ret i1 true\n"},
        Assembly{"OtherWay",
                 "  callbr void asm \"jmp\", \"!i\"() to label %a "
                 "[label %b]\na:\n  ret i1 true\n"
                 "b:\n  ret i1 false\n"},
        Assembly{"LastOfThree",
                 "  callbr void asm \"jmp\", \"!i,!i\"() to label %a "
                 "[label %b, label %c]\na:\n  ret i1 true\n"
                 "b:\n  ret i1 true\nc:\n  ret i1 false\n"},
        Assembly{"MemoryOfAJump",
                 "  callbr void asm \"jmp\", \"!i\"() to label %a "
                 "[label %b]\na:\n  %x = load i32, ptr %p\n"
                 "  %c = icmp eq i32 %x, 1\n  ret i1 %c\n"
                 "b:\n  ret i1 true\n"},
        Assembly{"EachWay",
                 "  callbr void asm \"jmp\", \"!i\"() to label %a "
                 "[label %b]\na:\n  ret i1 true\nb:\n  ret i1 true\n",
                 true}),
    [](const auto &named) { return std::string(named.param.name); });

TEST(PropertyTest, TheAssemblyOfAFileIsAssumedToBeNoPartOfTheProof) {
  constexpr std::string_view kProgram =
      "module asm \"made: ret\"\n"
      "declare void @made()\n"
      "define i1 @f() {\nentry:\n  ret i1 true\n}\n"
      "define i1 @g() {\nentry:\n  call void @made()\n  ret i1 true\n}\n";
  ASSERT_OK_AND_ASSIGN(Report report, ProveText(kProgram, "true f"));
  EXPECT_TRUE(report.same());
  EXPECT_THAT(report.pairs(), ElementsAreArray({"assembly_of_files"}));
  ASSERT_OK_AND_ASSIGN(report, ProveText(kProgram, "true g"));
  EXPECT_FALSE(report.same());
  EXPECT_THAT(FailuresOf(report), HasSubstr("the assembly of the program"));
  ASSERT_OK_AND_ASSIGN(report, ProveText(kProgram, "true g\ntrusted made"));
  EXPECT_TRUE(report.same());
  ASSERT_OK_AND_ASSIGN(
      report,
      ProveText("define i1 @f() {\nentry:\n  ret i1 true\n}\n", "true f"));
  EXPECT_THAT(report.assumptions, testing::IsEmpty());
}

// Whether anything goes to the call had no answer where the way to it begins.
TEST(PropertyTest, WhatIsTrustedOfACallThatIsNeverMadeMayBeFalse) {
  ASSERT_OK_AND_ASSIGN(Spec spec,
                       ParseSpec("true comes_to_none\ntrusted odd never"));
  LateSolver solver;
  ASSERT_OK_AND_ASSIGN(Report report, Prove(kTrusts, spec, solver, {}));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
}

TEST(PropertyTest, WhatIsTrustedIsListed) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(kTrusts,
                "true f\ntrue keeps\ntrusted odd more\ntrusted odd more\n"
                "trusted changes\nkeeps_none changes"));
  EXPECT_THAT(AssumedOf(report),
              Contains("odd returns where more and more holds"));
  EXPECT_THAT(AssumedOf(report),
              Contains("changes returns, and anything may be so then"));
  EXPECT_THAT(AssumedOf(report),
              Contains("changes leaves no address that it is given in "
                       "the memory"));
}

TEST(PropertyTest, OnlyWhereItCallsItselfIsNoProof) {
  auto calls_if = [](std::string_view one) {
    return absl::StrCat(
        "define i1 @again(i64 %n) {\nentry:\n"
        "  %a = call i1 @again(i64 %n)\n  ret i1 %a\n}\n"
        "define i1 @f(i64 %n) {\nentry:\n  %calls_it = icmp eq i64 1, ",
        one,
        "\n  br i1 %calls_it, label %calls, label %end\n"
        "calls:\n  %a = call i1 @again(i64 %n)\n  br label %end\n"
        "end:\n  ret i1 true\n}\n");
  };
  ASSERT_OK_AND_ASSIGN(Report report, ProveText(calls_if("0"), "true f"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  ASSERT_OK_AND_ASSIGN(report, ProveText(calls_if("1"), "true f"));
  EXPECT_THAT(FailuresOf(report), HasSubstr("which calls itself"));
}

TEST(PropertyTest, AVolatileLoadOfAPredicateIsNoneOfTheProgram) {
  constexpr std::string_view kProgram =
      "define zeroext i1 @is_one(ptr %p) {\nentry:\n"
      "  %v = load volatile i64, ptr %p\n"
      "  %is = icmp eq i64 %v, 1\n  ret i1 %is\n}\n"
      "define i1 @f(ptr %p) {\nentry:\n"
      "  %v = load volatile i64, ptr %p\n"
      "  %is = icmp eq i64 %v, 1\n  ret i1 %is\n}\n";
  ASSERT_OK_AND_ASSIGN(Report report,
                       ProveText(kProgram, "true f\nrequires f is_one"));
  EXPECT_THAT(FailuresOf(report), HasSubstr("the results differ"));
}

TEST(PropertyTest, AVolatileLoadInALoopIsNoneOfThoseBefore) {
  ASSERT_OK_AND_ASSIGN(Report report,
                       ProveText("define i1 @f(ptr %p, ptr %c) {\nentry:\n"
                                 "  %v = load volatile i64, ptr %p\n"
                                 "  %is = icmp eq i64 %v, 1\n"
                                 "  br i1 %is, label %loop, label %out\n"
                                 "loop:\n  %w = load volatile i64, ptr %p\n"
                                 "  %r = icmp eq i64 %w, 1\n"
                                 "  %m = load volatile i8, ptr %c\n"
                                 "  %more = trunc i8 %m to i1\n"
                                 "  br i1 %more, label %loop, label %end\n"
                                 "end:\n  ret i1 %r\nout:\n  ret i1 true\n}\n",
                                 "true f"));
  EXPECT_THAT(FailuresOf(report), HasSubstr("the results differ"));
}

// What `takes` was given it can have kept, and find again with no arguments.
TEST(PropertyTest, WhatACallWasGivenALaterOneMayChange) {
  constexpr std::string_view kKeeps =
      "declare void @takes(ptr)\ndeclare void @later()\n"
      "define i1 @f() {\nentry:\n"
      "  %a = alloca i64, align 8\n  store i64 1, ptr %a, align 8\n"
      "  call void @takes(ptr %a)\n  store i64 1, ptr %a, align 8\n"
      "  call void @later()\n  %n = load i64, ptr %a, align 8\n"
      "  %one = icmp eq i64 %n, 1\n  ret i1 %one\n}\n";
  constexpr std::string_view kTrusted =
      "true f\ntrusted takes\ntrusted later\n";
  ASSERT_OK_AND_ASSIGN(Report report, ProveText(kKeeps, kTrusted));
  EXPECT_THAT(FailuresOf(report), HasSubstr("the results differ"));
}

TEST(PropertyTest, WhatACallKeepsNoAddressOfIsNotFoundInTheMemory) {
  constexpr std::string_view kFinds =
      "@place = global ptr null\ndeclare void @takes(ptr)\n"
      "define i1 @f() {\nentry:\n"
      "  %a = alloca i64, align 8\n  call void @takes(ptr %a)\n"
      "  store i64 1, ptr %a, align 8\n"
      "  %p = load ptr, ptr @place, align 8\n  store i64 5, ptr %p, align 8\n"
      "  %n = load i64, ptr %a, align 8\n  %one = icmp eq i64 %n, 1\n"
      "  ret i1 %one\n}\n";
  ASSERT_OK_AND_ASSIGN(Report report,
                       ProveText(kFinds, "true f\ntrusted takes"));
  EXPECT_THAT(FailuresOf(report), HasSubstr("the results differ"));
  ASSERT_OK_AND_ASSIGN(
      report, ProveText(kFinds, "true f\ntrusted takes\nkeeps_none takes"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
}

// `%b` is given as a number, which may hold an address, too.
TEST(PropertyTest, WhatACallKeepsOfSomeParametersIsNotOfTheOthers) {
  constexpr std::string_view kFinds =
      "@place = global ptr null\ndeclare void @takes(ptr, i64)\n"
      "define i1 @f() {\nentry:\n"
      "  %a = alloca i64, align 8\n  %b = alloca i64, align 8\n"
      "  %to_b = ptrtoint ptr %b to i64\n"
      "  call void @takes(ptr %a, i64 %to_b)\n"
      "  store i64 1, ptr %a, align 8\n  store i64 1, ptr %b, align 8\n"
      "  %p = load ptr, ptr @place, align 8\n  store i64 5, ptr %p, align 8\n"
      "  %n = load i64, ptr ";
  constexpr std::string_view kIsOne =
      ", align 8\n  %one = icmp eq i64 %n, 1\n  ret i1 %one\n}\n";
  for (auto [line, read, failure] :
       {std::tuple("keeps_only takes 0", "%a", "the results differ"),
        std::tuple("keeps_only takes 0", "%b", ""),
        std::tuple("keeps_only takes 1", "%a", ""),
        std::tuple("keeps_only takes 1", "%b", "the results differ"),
        std::tuple("keeps_only takes 0 1", "%b", "the results differ")}) {
    ASSERT_OK_AND_ASSIGN(
        Report report,
        ProveText(absl::StrCat(kFinds, read, kIsOne),
                  absl::StrCat("true f\ntrusted takes\n", line)));
    EXPECT_EQ(report.same(), std::string_view(failure).empty())
        << line << " " << read;
    EXPECT_THAT(FailuresOf(report), HasSubstr(failure)) << line << " " << read;
    EXPECT_THAT(report.pairs(), Contains("keeps_only takes"));
  }
  ASSERT_OK_AND_ASSIGN(
      Report report, ProveText(absl::StrCat(kFinds, "%a", kIsOne),
                               "true f\ntrusted takes\nkeeps_only takes 0 1"));
  EXPECT_THAT(AssumedOf(report),
              Contains("takes leaves no address that it is given in the memory "
                       "but its parameters 0, 1"));
  // A call that does not give the one that is kept leaves nothing there.
  ASSERT_OK_AND_ASSIGN(
      report,
      ProveText(absl::StrReplaceAll(absl::StrCat(kFinds, "%a", kIsOne),
                                    {{"(ptr %a, i64 %to_b)", "(ptr %a)"}}),
                "true f\ntrusted takes\nkeeps_only takes 1"));
  EXPECT_TRUE(report.same()) << FailuresOf(report);
}

// A call that makes an object where there was none: %q has eight bytes, and may
// be at %p.
constexpr std::string_view kMakes =
    "declare i1 @bedrock_has_object(ptr, i64)\ndeclare ptr @makes()\n"
    "define i1 @made(ptr %q) {\nentry:\n"
    "  %is = call i1 @bedrock_has_object(ptr %q, i64 8)\n  ret i1 %is\n}\n";
constexpr std::string_view kTrustsMakes = "true f\ntrusted makes made\n";

TEST(PropertyTest, WhatACallMakesIsThere) {
  std::string uses =
      absl::StrCat(kMakes,
                   "define i1 @f() {\nentry:\n  %q = call ptr @makes()\n"
                   "  %r = getelementptr i8, ptr %q, i64 4\n"
                   "  %a = load i32, ptr %r, align 1\n  ret i1 true\n}\n");
  ASSERT_OK_AND_ASSIGN(Report report, ProveText(uses, kTrustsMakes));
  EXPECT_THAT(report.pairs(), ElementsAre("trusted makes"));
  ASSERT_OK_AND_ASSIGN(
      report, ProveText(uses, absl::StrCat(kTrustsMakes, "frees_none makes")));
  EXPECT_THAT(report.pairs(), ElementsAre("frees_none makes", "trusted makes"));
}

// What LLVM says of a function that gives memory: null, or so many bytes.
TEST(PropertyTest, WhatACallIsDeclaredToGiveIsThereIfItFreesNone) {
  auto uses = [](std::string_view attributes, std::string_view size,
                 std::string_view may_read) {
    return absl::StrCat(
        "declare ptr @makes(i32, i64)\ndefine i1 @f() {\nentry:\n"
        "  %q = call ptr @makes(i32 9, i64 ",
        size, ") ", attributes, "\n  %is = icmp ne ptr %q, null\n  br i1 ",
        may_read,
        ", label %read, label %end\nread:\n"
        "  %r = getelementptr i8, ptr %q, i64 4\n"
        "  %a = load i32, ptr %r, align 1\n  ret i1 true\nend:\n"
        "  ret i1 true\n}\n"
        "attributes #1 = { builtin allocsize(1) }\n"
        "attributes #2 = { allocsize(0,1) }\nattributes #3 = { willreturn }\n"
        "attributes #4 = { allocsize(0) }\nattributes #5 = { allocsize(2) }\n");
  };
  constexpr std::string_view kTrusted = "true f\ntrusted makes";
  constexpr std::string_view kFreesNone =
      "true f\ntrusted makes\nfrees_none makes";
  ASSERT_OK_AND_ASSIGN(Report report,
                       ProveText(uses("#1", "8", "%is"), kFreesNone));
  EXPECT_THAT(report.pairs(), ElementsAre("allocsize makes", "frees_none makes",
                                          "trusted makes"));
  // Too few, null, no word of it, and what is not followed: a product, a number
  // that is no address, and one that is not given.
  for (const std::string &program :
       {uses("#1", "7", "%is"), uses("#1", "8", "true"), uses("", "8", "%is"),
        uses("#2", "8", "%is"), uses("#3", "8", "%is"), uses("#4", "8", "%is"),
        uses("#5", "8", "%is")}) {
    ASSERT_OK_AND_ASSIGN(report, ProveText(program, kFreesNone));
    EXPECT_THAT(report.pairs(), Contains("memory f")) << program;
  }
  ASSERT_OK_AND_ASSIGN(report, ProveText(uses("#1", "8", "%is"), kTrusted));
  EXPECT_THAT(report.pairs(), Contains("memory f"));
  // No object is at a number.
  ASSERT_OK_AND_ASSIGN(
      report, ProveText("declare i32 @makes(i64)\ndefine i1 @f() {\nentry:\n"
                        "  %n = call i32 @makes(i64 8) #1\n  ret i1 true\n}\n"
                        "attributes #1 = { allocsize(0) }\n",
                        kFreesNone));
  EXPECT_THAT(report.pairs(), ElementsAre("frees_none makes", "trusted makes"));
}

// What is taken of a function whose source is there is a debt, and no trust.
TEST(PropertyTest, WhatIsSaidOfAnOwedFunctionHasToBeProven) {
  constexpr std::string_view kUses =
      "declare ptr @_Znwm(i64)\ndeclare void @logs()\n"
      "define i1 @f() {\nentry:\n"
      "  %q = call ptr @_Znwm(i64 8) #1\n  call void @logs()\n"
      "  ret i1 true\n}\nattributes #1 = { allocsize(0) }\n";
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(kUses,
                "true f\ntrusted logs\nowed _Znwm\nkeeps_none _Znwm\n"
                "frees_none _Znwm\nchanges_nothing _Znwm\nsets _Znwm"));
  constexpr std::string_view kNew = " operator new(unsigned long)";
  EXPECT_THAT(report.pairs(),
              ElementsAre(absl::StrCat("owed allocsize", kNew),
                          absl::StrCat("owed changes_nothing", kNew),
                          absl::StrCat("owed frees_none", kNew),
                          absl::StrCat("owed keeps_none", kNew),
                          absl::StrCat("owed new_handler", kNew),
                          absl::StrCat("owed", kNew),
                          absl::StrCat("owed sets", kNew), "trusted logs"));
  EXPECT_THAT(AssumedOf(report),
              ElementsAre("_Znwm gives null, or an object of the size that it "
                          "is declared to give",
                          "_Znwm changes no memory", "_Znwm ends no object",
                          "_Znwm leaves no address that it is given in the "
                          "memory",
                          "_Znwm calls no handler that may end one: no program "
                          "that links this sets a handler of `new`",
                          "_Znwm returns, and anything may be so then",
                          "_Znwm leaves no byte unset that it may set, also "
                          "where it fails",
                          "logs returns, and anything may be so then"));
  // That of an array has the handler too.
  ASSERT_OK_AND_ASSIGN(
      report, ProveText("declare ptr @_Znam(i64)\ndefine i1 @f() {\nentry:\n"
                        "  %q = call ptr @_Znam(i64 8)\n  ret i1 true\n}\n",
                        "true f\nowed _Znam\nfrees_none _Znam"));
  EXPECT_THAT(report.pairs(),
              Contains("owed new_handler operator new[](unsigned long)"));
}

// The same of whole objects.
constexpr std::string_view kWholesMade =
    "declare i1 @bedrock_is_object(ptr, i64)\ndeclare ptr @makes()\n"
    "define void @asks(ptr %p) {\nentry:\n  ret void\n}\n"
    "define i1 @whole(ptr %q) {\nentry:\n"
    "  %is = call i1 @bedrock_is_object(ptr %q, i64 8)\n  ret i1 %is\n}\n"
    "define void @takes_one(ptr %p) {\nentry:\n  ret void\n}\n"
    "define i1 @is_one(ptr %p) {\nentry:\n"
    "  %a = load i64, ptr %p, align 1\n  %c = icmp eq i64 %a, 1\n"
    "  ret i1 %c\n}\n"
    "define i1 @is_two(ptr %q) {\nentry:\n"
    "  %a = load i64, ptr %q, align 1\n  %c = icmp eq i64 %a, 2\n"
    "  ret i1 %c\n}\n"
    "define i1 @r_is_one(ptr %r) {\nentry:\n"
    "  %a = load i64, ptr %r, align 1\n  %c = icmp eq i64 %a, 1\n"
    "  ret i1 %c\n}\n"
    "define i1 @last_is_one(ptr %last) {\nentry:\n"
    "  %a = load i64, ptr %last, align 1\n  %c = icmp eq i64 %a, 1\n"
    "  ret i1 %c\n}\n"
    "define i1 @whole_of_two(ptr %q) {\nentry:\n"
    "  %is = call i1 @bedrock_is_object(ptr %q, i64 16)\n  ret i1 %is\n}\n"
    "define i1 @whole_last(ptr %last) {\nentry:\n"
    "  %is = call i1 @bedrock_is_object(ptr %last, i64 8)\n  ret i1 %is\n}\n"
    "define i1 @was_whole(ptr %p) {\nentry:\n"
    "  %is = call i1 @bedrock_is_object(ptr %p, i64 8)\n  ret i1 %is\n}\n"
    "define i1 @none(ptr %p) {\nentry:\n"
    "  %is = call i1 @bedrock_is_object(ptr %p, i64 8)\n"
    "  %not = xor i1 %is, true\n  ret i1 %not\n}\n"
    "define i1 @whole_if_any(ptr %p) {\nentry:\n"
    "  %is = call i1 @bedrock_is_object(ptr %p, i64 8)\n"
    "  %null = icmp eq ptr %p, null\n"
    "  %either = or i1 %null, %is\n  ret i1 %either\n}\n";

// A program, what is said of it, and what its proof has to have.
struct WholeMade {
  std::string_view name;
  std::string_view claim;
  std::string_view more;
  std::string_view failure = {};  // or none
  std::string_view pair = {};     // or that there is no `memory f`
};

class WholeMadeTest : public testing::TestWithParam<WholeMade> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(WholeMadeTest, IsNotWhatWasThereBefore) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(absl::StrCat(kWholesMade, GetParam().claim),
                absl::StrCat("true f\nfrees_none makes\n", GetParam().more)));
  if (GetParam().failure.empty()) {
    EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  } else {
    EXPECT_THAT(FailuresOf(report), HasSubstr(GetParam().failure));
  }
  if (GetParam().pair.empty()) {
    EXPECT_THAT(report.pairs(), Not(Contains(StartsWith("memory f"))));
  } else {
    EXPECT_THAT(report.pairs(), Contains(GetParam().pair));
  }
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, WholeMadeTest,
    testing::Values(
        // It returns false if `makes` gives a block at %p.
        WholeMade{"AClaimAsksBeforeAndAfter",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  %was = call i1 @bedrock_is_object(ptr %p, i64 8)\n"
                  "  br i1 %was, label %end, label %no\nno:\n"
                  "  %q = call ptr @makes()\n"
                  "  %is = call i1 @bedrock_is_object(ptr %p, i64 8)\n"
                  "  br i1 %is, label %made, label %end\n"
                  "made:\n  ret i1 false\nend:\n  ret i1 true\n}\n",
                  "trusted makes", "the results differ"},
        WholeMade{"APredicateSaysItBefore",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  %q = call ptr @makes()\n  %same = icmp eq ptr %q, %p\n"
                  "  br i1 %same, label %read, label %end\n"
                  "read:\n  %r = getelementptr i8, ptr %p, i64 8\n"
                  "  %a = load i32, ptr %r, align 1\n  ret i1 true\n"
                  "end:\n  ret i1 true\n}\n",
                  "trusted makes whole\nrequires f none", "", "memory f"},
        WholeMade{"AClaimAsksBefore",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  %was = call i1 @bedrock_is_object(ptr %p, i64 8)\n"
                  "  br i1 %was, label %end, label %no\nno:\n"
                  "  %q = call ptr @makes()\n  %same = icmp eq ptr %q, %p\n"
                  "  br i1 %same, label %read, label %end\n"
                  "read:\n  %r = getelementptr i8, ptr %p, i64 8\n"
                  "  %a = load i32, ptr %r, align 1\n  ret i1 true\n"
                  "end:\n  ret i1 true\n}\n",
                  "trusted makes whole", "", "memory f"},
        // It returns false if %p is null.
        WholeMade{"WhatMayBeNullIsNotWholeAfterTwoCalls",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  %q = call ptr @makes()\n  %r = call ptr @makes()\n"
                  "  %is = call i1 @bedrock_is_object(ptr %p, i64 8)\n"
                  "  ret i1 %is\n}\n",
                  "trusted makes\nrequires f whole_if_any",
                  "the results differ"},
        // What is not too little: the call ended none.
        WholeMade{"WhatWasWholeStillIs",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  %q = call ptr @makes()\n  call void @asks(ptr %p)\n"
                  "  ret i1 true\n}\n",
                  "trusted makes\ntrusted asks\nrequires asks was_whole\n"
                  "requires f was_whole"},
        WholeMade{"WhatIsMadeIsThere",
                  "define i1 @f() {\nentry:\n"
                  "  %q = call ptr @makes()\n"
                  "  store i64 1, ptr %q, align 1\n  ret i1 true\n}\n",
                  "trusted makes whole"},
        // The new one is apart from what was there, or is that.
        WholeMade{"WhatIsMadeIsApart",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  %q = call ptr @makes()\n  %same = icmp eq ptr %q, %p\n"
                  "  br i1 %same, label %end, label %two\ntwo:\n"
                  "  store i64 1, ptr %p, align 1\n"
                  "  store i64 2, ptr %q, align 1\n"
                  "  %a = load i64, ptr %p, align 1\n"
                  "  %c = icmp eq i64 %a, 1\n  ret i1 %c\n"
                  "end:\n  ret i1 true\n}\n",
                  "trusted makes whole\nrequires f was_whole"},
        // A call that may end objects ends none that is made after it.
        WholeMade{"WhatIsMadeAfterAnEndIsThere",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  call void @asks(ptr %p)\n  %q = call ptr @makes()\n"
                  "  store i64 1, ptr %q, align 1\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole"},
        WholeMade{"WhatWasThereBeforeAnEndIsNot",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  call void @asks(ptr %p)\n  %q = call ptr @makes()\n"
                  "  store i64 1, ptr %p, align 1\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\nrequires f was_whole", "",
                  "memory f"},
        WholeMade{"WhatIsMadeBetweenTwoEndsIsNotThere",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  call void @asks(ptr %p)\n  %q = call ptr @makes()\n"
                  "  call void @asks(ptr %p)\n"
                  "  store i64 1, ptr %q, align 1\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole", "", "memory f"},
        WholeMade{"ATurnMayMakeWhatTheNextOneUses",
                  "define i1 @f(ptr %p, i32 %n) {\nentry:\n"
                  "  %last = alloca ptr, align 8\n"
                  "  store ptr %p, ptr %last, align 8\n  br label %loop\n"
                  "loop:\n  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
                  "  %more = icmp ult i32 %i, %n\n"
                  "  br i1 %more, label %turn, label %end\nturn:\n"
                  "  %at = load ptr, ptr %last, align 8\n"
                  "  store i64 1, ptr %at, align 1\n"
                  "  call void @asks(ptr %at)\n  %q = call ptr @makes()\n"
                  "  store ptr %q, ptr %last, align 8\n"
                  "  %next = add i32 %i, 1\n  br label %loop\nend:\n"
                  "  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\nrequires f was_whole\n"
                  "holds f whole_last loop"},
        WholeMade{"ATurnMayEndWhatTheNextOneUses",
                  "define i1 @f(ptr %p, i32 %n) {\nentry:\n"
                  "  %last = alloca ptr, align 8\n"
                  "  store ptr %p, ptr %last, align 8\n  br label %loop\n"
                  "loop:\n  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
                  "  %more = icmp ult i32 %i, %n\n"
                  "  br i1 %more, label %turn, label %end\nturn:\n"
                  "  %at = load ptr, ptr %last, align 8\n"
                  "  store i64 1, ptr %at, align 1\n"
                  "  %q = call ptr @makes()\n"
                  "  store ptr %q, ptr %last, align 8\n"
                  "  call void @asks(ptr %q)\n  %next = add i32 %i, 1\n"
                  "  br label %loop\nend:\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\nrequires f was_whole\n"
                  "holds f whole_last loop",
                  "whole_last does not hold"},
        WholeMade{"TheFirstWayToAPlaceMayEndIt",
                  "define i1 @f(ptr %p, i32 %n, i1 %c) {\nentry:\n"
                  "  %q = call ptr @makes()\n"
                  "  br i1 %c, label %with, label %loop\nwith:\n"
                  "  call void @asks(ptr %p)\n  br label %loop\nloop:\n"
                  "  %i = phi i32 [ 0, %entry ], [ 0, %with ], "
                  "[ %next, %turn ]\n"
                  "  %more = icmp ult i32 %i, %n\n"
                  "  br i1 %more, label %turn, label %end\nturn:\n"
                  "  store i64 1, ptr %p, align 1\n  %next = add i32 %i, 1\n"
                  "  br label %loop\nend:\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\nrequires f was_whole", "",
                  "memory f"},
        WholeMade{"TheSecondWayToAPlaceMayEndIt",
                  "define i1 @f(ptr %p, i32 %n, i1 %c) {\nentry:\n"
                  "  %q = call ptr @makes()\n"
                  "  br i1 %c, label %loop, label %with\nwith:\n"
                  "  call void @asks(ptr %p)\n  br label %loop\nloop:\n"
                  "  %i = phi i32 [ 0, %entry ], [ 0, %with ], "
                  "[ %next, %turn ]\n"
                  "  %more = icmp ult i32 %i, %n\n"
                  "  br i1 %more, label %turn, label %end\nturn:\n"
                  "  store i64 1, ptr %p, align 1\n  %next = add i32 %i, 1\n"
                  "  br label %loop\nend:\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\nrequires f was_whole", "",
                  "memory f"},
        // %q may be where %p was, with another size and other bytes. Each of
        // these returns false then.
        WholeMade{"NothingOfTheOldOneIsKnownOfTheNewOne",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  store i64 1, ptr %p, align 1\n"
                  "  call void @asks(ptr %p)\n  %q = call ptr @makes()\n"
                  "  %same = icmp eq ptr %q, %p\n"
                  "  br i1 %same, label %read, label %end\nread:\n"
                  "  %a = load i64, ptr %q, align 1\n"
                  "  %c = icmp eq i64 %a, 1\n  ret i1 %c\nend:\n"
                  "  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole_of_two\n"
                  "requires f was_whole",
                  "the results differ"},
        WholeMade{"WhatItWasIsOnlyLookedAtAfterTheEnd",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  %was = call i1 @bedrock_is_object(ptr %p, i64 16)\n"
                  "  call void @asks(ptr %p)\n  %q = call ptr @makes()\n"
                  "  %same = icmp eq ptr %q, %p\n"
                  "  br i1 %same, label %at, label %end\nat:\n"
                  "  br i1 %was, label %no, label %end\nno:\n  ret i1 false\n"
                  "end:\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole", "the results differ"},
        WholeMade{"WhatItWasIsKnownAtAPlaceAfterTheEnd",
                  "define i1 @f(ptr %p, i32 %n) {\nentry:\n"
                  "  %q = call ptr @makes()\n  call void @asks(ptr %p)\n"
                  "  %is = call i1 @bedrock_is_object(ptr %p, i64 16)\n"
                  "  br i1 %is, label %loop, label %end\nloop:\n"
                  "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
                  "  %more = icmp ult i32 %i, %n\n"
                  "  br i1 %more, label %turn, label %no\nturn:\n"
                  "  %next = add i32 %i, 1\n  br label %loop\nno:\n"
                  "  ret i1 false\nend:\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\nrequires f was_whole",
                  "the results differ"},
        // To say that `asks` changes nothing says nothing of what it frees. So
        // the memory may still have the bytes of %p where %q is.
        WholeMade{"ItsBytesMayNotBeThoseOfTheEndedOne",
                  "define i1 @f(ptr %p) {\n"
                  "entry:\n  store i64 1, ptr %p, align 1\n"
                  "  call void @asks(ptr %p)\n  %q = call ptr @makes()\n"
                  "  %same = icmp eq ptr %q, %p\n"
                  "  br i1 %same, label %read, label %end\nread:\n"
                  "  %a = load i64, ptr %q, align 1\n"
                  "  %c = icmp eq i64 %a, 1\n  ret i1 %c\nend:\n"
                  "  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\n"
                  "requires f was_whole\nchanges_nothing asks\n"
                  "changes_nothing makes",
                  "", "memory f"},
        WholeMade{"NorThoseLeftByAChangeOfAVariable",
                  "define i1 @f(ptr %p) {\n"
                  "entry:\n  %v = alloca i64, align 8\n"
                  "  call void @asks(ptr %v)\n  %q = call ptr @makes()\n"
                  "  %a = load i64, ptr %q, align 1\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\nchanges_only asks 0\n"
                  "changes_nothing makes",
                  "", "memory f"},
        WholeMade{"NorThoseThatAnEarlierTurnLeft",
                  "define i1 @f(ptr %p, i32 %n) {\n"
                  "entry:\n  %last = alloca ptr, align 8\n"
                  "  store ptr %p, ptr %last, align 8\n  br label %loop\n"
                  "loop:\n  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
                  "  %more = icmp ult i32 %i, %n\n"
                  "  br i1 %more, label %turn, label %end\nturn:\n"
                  "  %at = load ptr, ptr %last, align 8\n"
                  "  %a = load i64, ptr %at, align 1\n"
                  "  call void @asks(ptr %at)\n  %q = call ptr @makes()\n"
                  "  store ptr %q, ptr %last, align 8\n"
                  "  %next = add i32 %i, 1\n  br label %loop\nend:\n"
                  "  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\n"
                  "requires f was_whole\nchanges_nothing asks\n"
                  "changes_nothing makes\nholds f whole_last loop",
                  "", "memory f"},
        // Each byte is any one, once a call may have changed all memory.
        WholeMade{"ItsBytesAreAnyAfterAChangeOfAllMemory",
                  "define i1 @f(ptr %p) {\n"
                  "entry:\n  store i64 1, ptr %p, align 1\n"
                  "  call void @asks(ptr %p)\n  %q = call ptr @makes()\n"
                  "  %same = icmp eq ptr %q, %p\n"
                  "  br i1 %same, label %read, label %end\nread:\n"
                  "  %a = load i64, ptr %q, align 1\n"
                  "  %c = icmp eq i64 %a, 1\n  ret i1 %c\nend:\n"
                  "  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\n"
                  "requires f was_whole\nchanges_nothing asks",
                  "the results differ"},
        WholeMade{"ItsBytesAreAnyAfterAChangeOfWhatMayBeThere",
                  "define i1 @f(ptr %p) {\n"
                  "entry:\n  call void @asks(ptr %p)\n"
                  "  %q = call ptr @makes()\n"
                  "  %a = load i64, ptr %q, align 1\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\nchanges_only asks 0\n"
                  "changes_nothing makes"},
        // A predicate lists no use, so it reads any bytes where %p may have
        // ended.
        WholeMade{"ARequiresLineReadsAnyBytes",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  store i64 1, ptr %p, align 1\n"
                  "  call void @asks(ptr %p)\n  %q = call ptr @makes()\n"
                  "  call void @takes_one(ptr %p)\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\n"
                  "changes_nothing asks\nchanges_nothing makes\n"
                  "requires f was_whole\ntrusted takes_one\n"
                  "requires takes_one is_one",
                  "takes_one is not called as the specification says"},
        WholeMade{"NorDoesItKnowThemOnceOneIsWrittenOver",
                  "define i1 @f(ptr %p, ptr %r) {\nentry:\n"
                  "  store i64 1, ptr %p, align 1\n  %q = call ptr @makes()\n"
                  "  call void @asks(ptr %p)\n"
                  "  store i64 2, ptr %p, align 1\n"
                  "  call void @takes_one(ptr %r)\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\n"
                  "changes_nothing asks\nchanges_nothing makes\n"
                  "requires f r_is_one\ntrusted takes_one\n"
                  "requires takes_one is_one",
                  "takes_one is not called as the specification says",
                  "memory f"},
        WholeMade{"NorAtAPlace",
                  "define i1 @f(ptr %r, i32 %n) {\nentry:\n"
                  "  %q = call ptr @makes()\n  call void @asks(ptr %r)\n"
                  "  br label %loop\nloop:\n"
                  "  %i = phi i32 [ 0, %entry ], [ %next, %loop ]\n"
                  "  %next = add i32 %i, 1\n"
                  "  %more = icmp ult i32 %next, %n\n"
                  "  br i1 %more, label %loop, label %end\nend:\n"
                  "  call void @takes_one(ptr %r)\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\n"
                  "changes_nothing asks\nchanges_nothing makes\n"
                  "requires f r_is_one\ntrusted takes_one\n"
                  "requires takes_one is_one",
                  "takes_one is not called as the specification says"},
        WholeMade{"NorDoesAHoldsLine",
                  "define i1 @f(ptr %p, i32 %n) {\nentry:\n"
                  "  %last = alloca ptr, align 8\n"
                  "  store ptr %p, ptr %last, align 8\n"
                  "  store i64 1, ptr %p, align 1\n  %q = call ptr @makes()\n"
                  "  br label %loop\nloop:\n"
                  "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
                  "  %more = icmp ult i32 %i, %n\n"
                  "  br i1 %more, label %turn, label %end\nturn:\n"
                  "  call void @asks(ptr %p)\n  %next = add i32 %i, 1\n"
                  "  br label %loop\nend:\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\n"
                  "changes_nothing asks\nchanges_nothing makes\n"
                  "requires f was_whole\nholds f last_is_one loop",
                  "last_is_one does not hold"},
        // It returns false if %q is where %p was, which had another number.
        WholeMade{"NorDoesWhatATrustedOneGives",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  store i64 1, ptr %p, align 1\n"
                  "  call void @asks(ptr %p)\n  %q = call ptr @makes()\n"
                  "  %same = icmp eq ptr %q, %p\n"
                  "  br i1 %same, label %no, label %end\nno:\n"
                  "  ret i1 false\nend:\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes is_two\n"
                  "changes_nothing asks\nchanges_nothing makes\n"
                  "requires f was_whole",
                  "the results differ"},
        // No call ends a variable or a global, and what is written is there.
        WholeMade{"OfAVariableAndAGlobalItKnowsThem",
                  "@g = global i64 0, align 8\ndefine i1 @f() {\nentry:\n"
                  "  %v = alloca i64, align 8\n"
                  "  store i64 1, ptr %v, align 8\n"
                  "  store i64 1, ptr @g, align 8\n  %q = call ptr @makes()\n"
                  "  call void @asks(ptr %v)\n"
                  "  call void @takes_one(ptr %v)\n"
                  "  call void @takes_one(ptr @g)\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\n"
                  "changes_nothing asks\nchanges_nothing makes\n"
                  "trusted takes_one\nrequires takes_one is_one\n"
                  "changes_nothing takes_one"},
        WholeMade{"AndOfWhatIsWrittenSince",
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  call void @asks(ptr %p)\n  %q = call ptr @makes()\n"
                  "  store i64 1, ptr %q, align 1\n"
                  "  call void @takes_one(ptr %q)\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\n"
                  "changes_nothing asks\nchanges_nothing makes\n"
                  "trusted takes_one\nrequires takes_one is_one",
                  "", "memory f"},
        // Nothing asks a predicate whether it reads behind a global, where %p
        // may be, or behind a variable.
        WholeMade{"NorIsItOfAGlobalIfItIsBehindIt",
                  "@g = global i64 0\n"
                  "define void @takes_at(i64 %n) {\nentry:\n  ret void\n}\n"
                  "define i1 @at_is_one(i64 %n) {\nentry:\n"
                  "  %at = getelementptr i8, ptr @g, i64 %n\n"
                  "  %a = load i64, ptr %at, align 1\n"
                  "  %c = icmp eq i64 %a, 1\n  ret i1 %c\n}\n"
                  "define i1 @f(ptr %p, i64 %n) {\nentry:\n"
                  "  %q = call ptr @makes()\n"
                  "  %at = getelementptr i8, ptr @g, i64 %n\n"
                  "  %same = icmp eq ptr %at, %p\n"
                  "  br i1 %same, label %on, label %end\non:\n"
                  "  store i64 1, ptr %p, align 1\n"
                  "  call void @asks(ptr %p)\n"
                  "  call void @takes_at(i64 %n)\n  br label %end\nend:\n"
                  "  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes\nchanges_nothing asks\n"
                  "trusted takes_at\nrequires takes_at at_is_one",
                  "takes_at is not called as the specification says",
                  "memory f"},
        WholeMade{"NorOfAConstant",
                  "@g = external constant i64\n"
                  "define void @takes_at(i64 %n) {\nentry:\n  ret void\n}\n"
                  "define i1 @at_is_one(i64 %n) {\nentry:\n"
                  "  %at = getelementptr i8, ptr @g, i64 %n\n"
                  "  %a = load i64, ptr %at, align 1\n"
                  "  %c = icmp eq i64 %a, 1\n  ret i1 %c\n}\n"
                  "define i1 @f(ptr %p, i64 %n) {\nentry:\n"
                  "  %q = call ptr @makes()\n"
                  "  %at = getelementptr i8, ptr @g, i64 %n\n"
                  "  %same = icmp eq ptr %at, %p\n"
                  "  br i1 %same, label %on, label %end\non:\n"
                  "  store i64 1, ptr %p, align 1\n"
                  "  call void @asks(ptr %p)\n"
                  "  call void @takes_at(i64 %n)\n  br label %end\nend:\n"
                  "  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes\nchanges_nothing asks\n"
                  "trusted takes_at\nrequires takes_at at_is_one",
                  "takes_at is not called as the specification says",
                  "memory f"},
        WholeMade{"NorOfAVariable",
                  "@kept = global ptr null\n"
                  "define void @takes_at(ptr %x, i64 %n) {\nentry:\n"
                  "  ret void\n}\n"
                  "define i1 @at_is_one(ptr %x, i64 %n) {\nentry:\n"
                  "  %at = getelementptr i8, ptr %x, i64 %n\n"
                  "  %a = load i64, ptr %at, align 1\n"
                  "  %c = icmp eq i64 %a, 1\n  ret i1 %c\n}\n"
                  "define i1 @f(i64 %n) {\nentry:\n"
                  "  %x = alloca i64, align 8\n"
                  "  store ptr %x, ptr @kept, align 8\n"
                  "  %q = call ptr @makes()\n"
                  "  %at = getelementptr i8, ptr %x, i64 %n\n"
                  "  %same = icmp eq ptr %at, %q\n"
                  "  br i1 %same, label %on, label %end\non:\n"
                  "  store i64 1, ptr %q, align 1\n"
                  "  call void @asks(ptr %q)\n"
                  "  call void @takes_at(ptr %x, i64 %n)\n"
                  "  br label %end\nend:\n  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes\nchanges_nothing asks\n"
                  "trusted takes_at\nrequires takes_at at_is_one",
                  "takes_at is not called as the specification says",
                  "memory f"},
        // Where a variable is gone, another may be, or what a call makes.
        WholeMade{"NorOfAVariableThatIsGone",
                  "declare void @llvm.lifetime.end.p0(ptr)\n"
                  "@kept = global ptr null\n"
                  "define i1 @f() {\nentry:\n"
                  "  %x = alloca i64, align 8\n"
                  "  store ptr %x, ptr @kept, align 8\n"
                  "  %q = call ptr @makes()\n"
                  "  store i64 1, ptr %x, align 8\n"
                  "  call void @llvm.lifetime.end.p0(ptr %x)\n"
                  "  call void @takes_one(ptr %x)\n  ret i1 true\n}\n",
                  "trusted makes\ntrusted takes_one\n"
                  "requires takes_one is_one",
                  "takes_one is not called as the specification says"},
        // The number reads %p by no pair of its own, also where the turn began.
        WholeMade{"NorDoesANumberWhereTheTurnBegan",
                  "@g = global i64 0\n"
                  "define i64 @left(ptr %p) {\nentry:\n"
                  "  %a = load i64, ptr %p, align 1\n  ret i64 %a\n}\n"
                  "define i1 @f(ptr %p) {\nentry:\n"
                  "  %q = call ptr @makes()\n  br label %loop\nloop:\n"
                  "  %a = load i64, ptr %p, align 1\n"
                  "  %more = icmp ne i64 %a, 0\n"
                  "  br i1 %more, label %turn, label %end\nturn:\n"
                  "  store i64 1, ptr @g, align 8\n"
                  "  call void @asks(ptr %p)\n  %next = sub i64 %a, 1\n"
                  "  store i64 %next, ptr %p, align 1\n  br label %loop\nend:\n"
                  "  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes\nchanges_nothing asks\n"
                  "ends f left loop",
                  "left is not less after a turn", "memory f"},
        // Where a turn began, nobody knows whether %p was there. If not, the
        // number was 0.
        WholeMade{"WhatATurnMakesWasNotThereWhereItBegan",
                  "declare i1 @bedrock_has_object(ptr, i64)\n"
                  "define i32 @left(ptr %p, i32 %i) {\nentry:\n"
                  "  %is = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
                  "  br i1 %is, label %some, label %none\nsome:\n"
                  "  %left = sub i32 5, %i\n  ret i32 %left\nnone:\n"
                  "  ret i32 0\n}\ndefine i1 @f(ptr %p) {\nentry:\n"
                  "  %i = alloca i32, align 4\n"
                  "  store i32 0, ptr %i, align 4\n  br label %loop\nloop:\n"
                  "  %is = load i32, ptr %i, align 4\n"
                  "  %more = icmp ult i32 %is, 3\n"
                  "  br i1 %more, label %turn, label %end\nturn:\n"
                  "  call void @asks(ptr %p)\n  %q = call ptr @makes()\n"
                  "  %next = add i32 %is, 1\n"
                  "  store i32 %next, ptr %i, align 4\n"
                  "  %same = icmp eq ptr %q, %p\n"
                  "  br i1 %same, label %loop, label %end\nend:\n"
                  "  ret i1 true\n}\n",
                  "trusted asks\ntrusted makes whole\nends f left loop",
                  "left is not less after a turn"}),
    [](const auto &each) { return std::string(each.param.name); });

// What was no object before the call may be one after it. So the way to this
// read, behind its eight bytes, is not one that nothing comes to.
constexpr std::string_view kReadsBehind =
    "read:\n  %r = getelementptr i8, ptr %p, i64 8\n"
    "  %a = load i32, ptr %r, align 1\n  ret i1 true\n"
    "end:\n  ret i1 true\n}\n";

TEST(PropertyTest, WhereNoneWasACallMayMakeAnObject) {
  for (std::string_view claim :
       {"define i1 @f(ptr %p) {\nentry:\n"
        "  %was = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
        "  br i1 %was, label %end, label %no\nno:\n"
        "  %q = call ptr @makes()\n  %same = icmp eq ptr %q, %p\n"
        "  br i1 %same, label %read, label %end\n",
        // The answer is only looked at after the call.
        "define i1 @f(ptr %p) {\nentry:\n"
        "  %was = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
        "  %q = call ptr @makes()\n  %same = icmp eq ptr %q, %p\n"
        "  br i1 %same, label %at, label %end\nat:\n"
        "  br i1 %was, label %end, label %read\n",
        // The call is in a loop.
        "define i1 @f(ptr %p, i32 %n) {\nentry:\n"
        "  %was = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
        "  br i1 %was, label %end, label %loop\nloop:\n"
        "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
        "  %more = icmp ult i32 %i, %n\n"
        "  br i1 %more, label %turn, label %after\nturn:\n"
        "  %q = call ptr @makes()\n  %next = add i32 %i, 1\n"
        "  br label %loop\nafter:\n"
        "  %is = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
        "  br i1 %is, label %read, label %end\n"}) {
    std::string program = absl::StrCat(kMakes, claim, kReadsBehind);
    ASSERT_OK_AND_ASSIGN(Report report, ProveText(program, kTrustsMakes));
    EXPECT_THAT(report.pairs(), ElementsAre("memory f", "trusted makes"))
        << claim;
    ASSERT_OK_AND_ASSIGN(
        report,
        ProveText(program, absl::StrCat(kTrustsMakes, "frees_none makes")));
    EXPECT_THAT(report.pairs(),
                ElementsAre("frees_none makes", "memory f", "trusted makes"))
        << claim;
  }
}

// A claim about a call of a stand-in: the body of each.
struct StandsIn {
  std::string_view name;
  std::string_view stand_in;      // of (ptr %p, i64 %n), returns an i64
  std::string_view claim;         // of (i64 %n), with two numbers at %v
  std::string_view failure = {};  // none if it is proven
  std::string_view spec = "true f\nstand_in g";
};

std::string TextOf(const StandsIn &given) {
  return absl::StrCat(
      "declare void @crucible_assume(i8, ptr, i32)\n"
      "declare void @crucible_assert(i8, ptr, i32)\n"
      "declare void @crucible_havoc_memory(ptr, i64)\n"
      "declare i8 @crucible_int8_t(ptr)\n"
      "declare i64 @crucible_int64_t(ptr)\n"
      "declare i1 @bedrock_has_object(ptr, i64)\n"
      "define i64 @g(ptr %p, i64 %n) {\nentry:\n",
      given.stand_in,
      "}\ndefine i1 @f(i64 %n) {\nentry:\n"
      "  %v = alloca [2 x i64], align 8\n"
      "  %second = getelementptr i64, ptr %v, i64 1\n"
      "  store i64 1, ptr %v, align 8\n"
      "  store i64 1, ptr %second, align 8\n",
      given.claim, "}\n");
}

class StandInTest : public testing::TestWithParam<StandsIn> {};

// No proof: as for TrustedTest.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(StandInTest, MayBeAllThatItSaysAndNoMore) {
  ASSERT_OK_AND_ASSIGN(Report report,
                       ProveText(TextOf(GetParam()), GetParam().spec));
  if (GetParam().failure.empty()) {
    EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  } else {
    EXPECT_THAT(FailuresOf(report), HasSubstr(GetParam().failure));
  }
}

// Any number that is less than %n.
constexpr std::string_view kAnyLess =
    "  %any = call i64 @crucible_int64_t(ptr null)\n"
    "  %less = icmp ult i64 %any, %n\n  %says = zext i1 %less to i8\n"
    "  call void @crucible_assume(i8 %says, ptr null, i32 0)\n"
    "  ret i64 %any\n";
// The address that it is given.
constexpr std::string_view kItself =
    "  %any = call i64 @crucible_int64_t(ptr null)\n"
    "  %at = ptrtoint ptr %p to i64\n"
    "  %same = icmp eq i64 %any, %at\n  %says = zext i1 %same to i8\n"
    "  call void @crucible_assume(i8 %says, ptr null, i32 0)\n"
    "  ret i64 %any\n";
// Any bytes, as many as %n.
constexpr std::string_view kAnyBytesThere =
    "  call void @crucible_havoc_memory(ptr %p, i64 %n)\n  ret i64 0\n";
// Needs %n to be 8.
constexpr std::string_view kNeedsEight =
    "  %eight = icmp eq i64 %n, 8\n  %says = zext i1 %eight to i8\n"
    "  call void @crucible_assert(i8 %says, ptr null, i32 0)\n  ret i64 0\n";
// Needs %n bytes at %p.
constexpr std::string_view kNeedsAnObject =
    "  %is = call i1 @bedrock_has_object(ptr %p, i64 %n)\n"
    "  %says = zext i1 %is to i8\n"
    "  call void @crucible_assert(i8 %says, ptr null, i32 0)\n  ret i64 0\n";
constexpr std::string_view kSaysNo =
    "  call void @crucible_assume(i8 0, ptr null, i32 0)\n  ret i64 0\n";
// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, StandInTest,
    testing::Values(
        StandsIn{"WhatIsAssumed", kAnyLess,
                 "  %r = call i64 @g(ptr %v, i64 7)\n"
                 "  %c = icmp ult i64 %r, 7\n  ret i1 %c\n"},
        StandsIn{"NoMoreThanIsAssumed", kAnyLess,
                 "  %r = call i64 @g(ptr %v, i64 7)\n"
                 "  %c = icmp ult i64 %r, 6\n  ret i1 %c\n",
                 "the results differ"},
        StandsIn{"AnotherEachTime", kAnyLess,
                 "  %r = call i64 @g(ptr %v, i64 7)\n"
                 "  %s = call i64 @g(ptr %v, i64 7)\n"
                 "  %c = icmp eq i64 %r, %s\n  ret i1 %c\n",
                 "the results differ"},
        // No number is less than 0.
        StandsIn{"WhatCantBe", kAnyLess,
                 "  %r = call i64 @g(ptr %v, i64 0)\n  ret i1 false\n",
                 "what a stand-in assumes can't be true"},
        StandsIn{"WhatIsNever", kSaysNo,
                 "  %r = call i64 @g(ptr %v, i64 0)\n  ret i1 false\n",
                 "what a stand-in assumes can't be true"},
        // The second way to the call is one that nothing comes.
        StandsIn{"WhatCantBeOnOneOfTwoWays", kSaysNo,
                 "  %square = mul i64 %n, %n\n  %low = and i64 %square, 3\n"
                 "  %never = icmp eq i64 %low, 2\n"
                 "  br i1 %never, label %one, label %other\n"
                 "one:\n  br label %calls\nother:\n  br label %calls\n"
                 "calls:\n  %k = phi i64 [ 1, %one ], [ 2, %other ]\n"
                 "  %r = call i64 @g(ptr %v, i64 %k)\n  ret i1 true\n",
                 "what a stand-in assumes can't be true"},
        // Less than 0 on one way, and less than 2 on the other.
        StandsIn{"WhatCanBeOnOneOfTwoWays", kAnyLess,
                 "  %odd = trunc i64 %n to i1\n"
                 "  br i1 %odd, label %one, label %other\n"
                 "one:\n  br label %calls\nother:\n  br label %calls\n"
                 "calls:\n  %k = phi i64 [ 2, %one ], [ 0, %other ]\n"
                 "  %r = call i64 @g(ptr %v, i64 %k)\n  ret i1 true\n"},
        StandsIn{"WhatCanBeOnTheOtherWay", kAnyLess,
                 "  %odd = trunc i64 %n to i1\n"
                 "  br i1 %odd, label %one, label %other\n"
                 "one:\n  br label %calls\nother:\n  br label %calls\n"
                 "calls:\n  %k = phi i64 [ 0, %one ], [ 2, %other ]\n"
                 "  %r = call i64 @g(ptr %v, i64 %k)\n  ret i1 true\n"},
        StandsIn{"WhatCantBeWhereNothingComes", kSaysNo,
                 "  %square = mul i64 %n, %n\n  %low = and i64 %square, 3\n"
                 "  %never = icmp eq i64 %low, 2\n"
                 "  br i1 %never, label %calls, label %end\ncalls:\n"
                 "  %r = call i64 @g(ptr %v, i64 0)\n  ret i1 false\n"
                 "end:\n  ret i1 true\n"},
        StandsIn{"AnyByte",
                 "  %any = call i8 @crucible_int8_t(ptr null)\n"
                 "  %wide = zext i8 %any to i64\n  ret i64 %wide\n",
                 "  %r = call i64 @g(ptr %v, i64 0)\n"
                 "  %c = icmp ult i64 %r, 255\n  ret i1 %c\n",
                 "the results differ"},
        StandsIn{"WhatItWasGiven", kItself,
                 "  %r = call i64 @g(ptr %v, i64 0)\n"
                 "  %at = ptrtoint ptr %v to i64\n"
                 "  %c = icmp eq i64 %r, %at\n  ret i1 %c\n"},
        // That can be, or this would be proven.
        StandsIn{"NothingFromWhatItWasGiven", kItself,
                 "  %r = call i64 @g(ptr %v, i64 0)\n  ret i1 false\n",
                 "the results differ"},
        StandsIn{"AnAddressOfAGlobal",
                 "  %any = call i64 @crucible_int64_t(ptr null)\n"
                 "  %same = icmp eq i64 %any, ptrtoint (ptr @g to i64)\n"
                 "  %says = zext i1 %same to i8\n"
                 "  call void @crucible_assume(i8 %says, ptr null, i32 0)\n"
                 "  ret i64 %any\n",
                 "  %r = call i64 @g(ptr %v, i64 0)\n  ret i1 false\n",
                 "the results differ"},
        StandsIn{"TheEndOfWhatItWasGiven",
                 "  %any = call i64 @crucible_int64_t(ptr null)\n"
                 "  %at = ptrtoint ptr %p to i64\n"
                 "  %end = add i64 %at, 16\n"
                 "  %same = icmp eq i64 %any, %end\n"
                 "  %says = zext i1 %same to i8\n"
                 "  call void @crucible_assume(i8 %says, ptr null, i32 0)\n"
                 "  ret i64 %any\n",
                 "  %r = call i64 @g(ptr %v, i64 0)\n  ret i1 false\n",
                 "the results differ"},
        StandsIn{"NoVariableThatItCantKnow",
                 "  %any = call i64 @crucible_int64_t(ptr null)\n"
                 "  ret i64 %any\n",
                 "  %r = call i64 @g(ptr null, i64 0)\n"
                 "  %to = inttoptr i64 %r to ptr\n"
                 "  store i64 5, ptr %to, align 8\n"
                 "  %a = load i64, ptr %v, align 8\n"
                 "  %c = icmp eq i64 %a, 1\n  ret i1 %c\n"},
        // After its loop it is not known what it was given, so that may be it.
        StandsIn{"AnyNumberAfterALoop",
                 "  br label %again\nagain:\n"
                 "  %i = phi i64 [ 0, %entry ], [ %j, %again ]\n"
                 "  %j = add i64 %i, 1\n  %more = icmp ult i64 %j, %n\n"
                 "  br i1 %more, label %again, label %done\ndone:\n"
                 "  %any = call i64 @crucible_int64_t(ptr null)\n"
                 "  ret i64 %any\n",
                 "  %r = call i64 @g(ptr %v, i64 %n)\n"
                 "  %at = ptrtoint ptr %v to i64\n"
                 "  %c = icmp ne i64 %r, %at\n  ret i1 %c\n",
                 "the results differ"},
        // That is no call of crux's, and its arguments are not there to read.
        StandsIn{"ACallWithoutArguments",
                 "  call void @crucible_assume()\n  ret i64 0\n",
                 "  %r = call i64 @g(ptr %v, i64 0)\n  ret i1 true\n"},
        StandsIn{"WhatItWritesToNoVariable", kAnyBytesThere,
                 "  %to = inttoptr i64 %n to ptr\n"
                 "  %was = load i64, ptr %to, align 8\n"
                 "  %r = call i64 @g(ptr %to, i64 8)\n"
                 "  %a = load i64, ptr %to, align 8\n"
                 "  %c = icmp eq i64 %a, %was\n  ret i1 %c\n",
                 "the results differ"},
        StandsIn{"WhatItWrites", kAnyBytesThere,
                 "  %r = call i64 @g(ptr %v, i64 8)\n"
                 "  %a = load i64, ptr %v, align 8\n"
                 "  %c = icmp eq i64 %a, 1\n  ret i1 %c\n",
                 "the results differ"},
        StandsIn{"WhatIsBesideThat", kAnyBytesThere,
                 "  %r = call i64 @g(ptr %v, i64 8)\n"
                 "  %a = load i64, ptr %second, align 8\n"
                 "  %c = icmp eq i64 %a, 1\n  ret i1 %c\n"},
        StandsIn{"MoreThanIsThere", kAnyBytesThere,
                 "  %r = call i64 @g(ptr %v, i64 17)\n  ret i1 true\n",
                 "may be undefined: a write in &0:v"},
        StandsIn{"WhatItRequires", kNeedsEight,
                 "  %r = call i64 @g(ptr %v, i64 8)\n  ret i1 true\n"},
        StandsIn{"AnObjectThatItRequires", kNeedsAnObject,
                 "  %r = call i64 @g(ptr %v, i64 16)\n  ret i1 true\n"},
        StandsIn{"ALargerObjectThanThereIs", kNeedsAnObject,
                 "  %r = call i64 @g(ptr %v, i64 17)\n  ret i1 true\n",
                 "a function is not called as it requires"},
        StandsIn{"AnObjectThatNobodySaysIsThere", kNeedsAnObject,
                 "  %p = inttoptr i64 %n to ptr\n"
                 "  %r = call i64 @g(ptr %p, i64 8)\n  ret i1 true\n",
                 "a function is not called as it requires"},
        StandsIn{"AnObjectThatTheCallerAskedFor", kNeedsAnObject,
                 "  %p = inttoptr i64 %n to ptr\n"
                 "  %is = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
                 "  br i1 %is, label %yes, label %no\nyes:\n"
                 "  %r = call i64 @g(ptr %p, i64 8)\n  ret i1 true\nno:\n"
                 "  ret i1 true\n"},
        StandsIn{"OtherThanItRequires", kNeedsEight,
                 "  %r = call i64 @g(ptr %v, i64 %n)\n  ret i1 true\n",
                 "a function is not called as it requires"},
        StandsIn{"OfWhatNothingSet",
                 "  %unset = alloca i8, align 1\n"
                 "  %says = load i8, ptr %unset, align 1\n"
                 "  call void @crucible_assume(i8 %says, ptr null, i32 0)\n"
                 "  ret i64 0\n",
                 "  %r = call i64 @g(ptr %v, i64 8)\n  ret i1 true\n",
                 "what a stand-in says that depends on what nothing set"},
        // Elsewhere that would be to trust what no line says.
        StandsIn{"OutsideOfAStandIn", kAnyLess,
                 "  %r = call i64 @g(ptr %v, i64 7)\n"
                 "  %c = icmp ult i64 %r, 7\n  ret i1 %c\n",
                 "the results differ", "true f"}),
    [](const auto &each) { return std::string(each.param.name); });

// The real one may have left any of them as it was.
TEST(PropertyTest, WhatAStandInWritesMayBeUnsetWhereItWas) {
  auto claim = [](std::string_view before, std::string_view address) {
    return absl::StrCat(before, "  %r = call i64 @g(ptr ", address,
                        ", i64 8)\n  %a = load i64, ptr ", address,
                        ", align 8\n  %c = icmp eq i64 %a, 1\n"
                        "  br i1 %c, label %one, label %end\none:\n"
                        "  br label %end\nend:\n  ret i1 true\n");
  };
  // That `%some` is the address of a variable no term says.
  constexpr std::string_view kSome =
      "  %other = alloca i64, align 8\n  %is_first = icmp eq i64 %n, 0\n"
      "  %some = select i1 %is_first, ptr %other, ptr %v\n"
      "  %to = inttoptr i64 %n to ptr\n";
  std::string with_call =
      absl::StrCat(kSome, "  %s = call i64 @g(ptr %some, i64 8)\n");
  // Both are set, and so is what is at an address that is in neither.
  std::string with_all = absl::StrCat(kSome,
                                      "  store i64 1, ptr %other, align 8\n"
                                      "  store i64 1, ptr %to, align 8\n");
  struct Case {
    std::string_view before;
    std::string_view address;
    std::vector<std::string_view> pairs;
  };
  std::vector<std::string_view> all = {"alignment f", "memory f", "memory g",
                                       "stand_in g", "unset_or_null f"};
  std::vector<std::string_view> all_set = all;
  all_set.pop_back();
  std::vector<Case> each = {
      {.before = kSome,
       .address = "%other",
       .pairs = {"stand_in g", "unset_or_null f"}},
      {.before = kSome, .address = "%v", .pairs = {"stand_in g"}},
      {.before = kSome, .address = "%some", .pairs = all},
      {.before = with_call, .address = "%some", .pairs = all},
      {.before = with_all, .address = "%some", .pairs = all_set},
      // A number that came before them is the address of none.
      {.before = kSome, .address = "%to", .pairs = all_set}};
  for (const auto &[before, address, pairs] : each) {
    ASSERT_OK_AND_ASSIGN(Report report,
                         ProveText(TextOf({.name = {},
                                           .stand_in = kAnyBytesThere,
                                           .claim = claim(before, address)}),
                                   "true f\nstand_in g"));
    EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
    EXPECT_THAT(report.pairs(), ElementsAreArray(pairs)) << before << address;
  }
}

// A call that was not given a variable has not set it either.
TEST(PropertyTest, WhatNothingSetIsUnsetAfterACall) {
  constexpr std::string_view kLoops =
      "  br label %loop\nloop:\n"
      "  %i = phi i64 [ 0, %entry ], [ %j, %loop ]\n  %j = add i64 %i, 1\n"
      "  %is = icmp ult i64 %j, %n\n  br i1 %is, label %loop, label %on\n"
      "on:\n";
  auto given = [](std::string_view address) {
    return absl::StrCat("  %r = call i64 @g(ptr ", address, ", i64 8)\n");
  };
  for (const auto &[then, address] :
       std::vector<std::pair<std::string, std::string_view>>{
           {"", "%one_of_them"},
           {std::string(kLoops), "%unset"},
           {given("%unset"), "%unset"},
           {given("%one_of_them"), "%one_of_them"}}) {
    std::string claim = absl::StrCat(
        "  %unset = alloca i64, align 8\n"
        "  %is_first = icmp eq i64 %n, 0\n"
        "  %one_of_them = select i1 %is_first, ptr %unset, ptr %v\n"
        "  %q = call i64 @g(ptr %v, i64 8)\n  call void @other()\n",
        then, "  %a = load i64, ptr ", address,
        ", align 8\n  %c = icmp eq i64 %a, 1\n"
        "  br i1 %c, label %one, label %end\none:\n  br label %end\n"
        "end:\n  ret i1 true\n");
    ASSERT_OK_AND_ASSIGN(
        Report report,
        ProveText(absl::StrCat("declare void @other()\n",
                               TextOf({.name = {},
                                       .stand_in = kAnyBytesThere,
                                       .claim = claim})),
                  "true f\nstand_in g\ntrusted other"));
    EXPECT_THAT(
        absl::StrCat(FailuresOf(report), absl::StrJoin(report.pairs(), "\n")),
        testing::AnyOf(HasSubstr("what nothing set"),
                       HasSubstr("unset_or_null f")))
        << then << address;
  }
}

// A function that is not followed may leave unset what it was given, as one
// that fails does. Only a `sets` line says otherwise, and it is a pair.
TEST(PropertyTest, WhatACallMaySetIsUnsetAfterItWithoutALine) {
  // With an address of which it is not known whose it is, and %unset's known.
  constexpr std::string_view kGivenAny =
      "store ptr %unset, ptr %to, align 8\n"
      "  %n = ptrtoint ptr %to to i64\n"
      "  %d = sitofp i64 %n to double\n"
      "  %m = bitcast double %d to i64\n"
      "  %q = inttoptr i64 %m to ptr\n"
      "  call void @other(ptr %q)";
  for (const auto &[spec, call, fails] :
       std::vector<std::tuple<std::string_view, std::string_view, bool>>{
           {"", "call void @other(ptr %unset)", true},
           {"trusted other", "call void @other(ptr %unset)", true},
           {"trusted other\nchanges_only other 0",
            "call void @other(ptr %unset)", true},
           {"", "call void %to(ptr %unset)", true},
           {"trusted other\nsets other", "call void @other(ptr %unset)", false},
           {"trusted other\nchanges_only other 0\nsets other",
            "call void @other(ptr %unset)", false},
           // It may be given the address of any.
           {"trusted other",
            "store ptr %unset, ptr %to, align 8\n"
            "  %l = load ptr, ptr %to, align 8\n"
            "  call void @other(ptr %l)",
            true},
           {"trusted other", kGivenAny, true},
           {"trusted other\nsets other", kGivenAny, false},
           // It can't have set what it was not given.
           {"trusted other\nsets other", "call void @other(ptr %v)", true},
           {"trusted other\nchanges_nothing other\nsets other",
            "call void @other(ptr %unset)", true}}) {
    ASSERT_OK_AND_ASSIGN(
        Report report,
        ProveText(absl::StrCat("declare void @other(ptr)\n"
                               "define i1 @f(ptr %to) {\nentry:\n"
                               "  %v = alloca i64, align 8\n"
                               "  %unset = alloca i64, align 8\n"
                               "  store i64 1, ptr %v, align 8\n  ",
                               call,
                               "\n  %a = load i64, ptr %unset, align 8\n"
                               "  %c = icmp eq i64 %a, 1\n"
                               "  br i1 %c, label %one, label %end\none:\n"
                               "  br label %end\nend:\n  ret i1 true\n}\n"),
                  absl::StrCat("true f\n", spec)));
    EXPECT_EQ(absl::StrContains(FailuresOf(report), "what nothing set"), fails)
        << spec << call << FailuresOf(report);
    EXPECT_EQ(report.pairs().contains("sets other"),
              absl::StrContains(spec, "sets other"))
        << spec << call;
  }
}

// Where it is not known what of a variable is read, that it is set is taken for
// granted, as of one that no call was given.
TEST(PropertyTest, AReadOfSomePartOfWhatACallMayLeaveUnsetIsAPair) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText("declare void @other(ptr)\n"
                "define i1 @f(i64 %n) {\nentry:\n"
                "  %v = alloca [2 x i64], align 8\n"
                "  call void @other(ptr %v)\n"
                "  %i = and i64 %n, 1\n"
                "  %at = getelementptr [2 x i64], ptr %v, i64 0, i64 %i\n"
                "  %a = load i64, ptr %at, align 8\n"
                "  %c = icmp eq i64 %a, 1\n"
                "  br i1 %c, label %one, label %end\none:\n"
                "  br label %end\nend:\n  ret i1 true\n}\n",
                "true f\ntrusted other"));
  EXPECT_THAT(report.pairs(), Contains("unset_or_null f"));
}

// What `@f` gives `@change`, and what is said of that.
struct Changes {
  std::string_view spec;   // more of it
  std::string_view given;  // the arguments
  std::string_view claim;  // whose number is 1 after the call, as before
  bool is_proven;
};

class ChangesTest : public testing::TestWithParam<Changes> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(ChangesTest, AllElseIsAsItWas) {
  auto [more, given, claim, is_proven] = GetParam();
  std::string program = absl::StrCat(
      "declare void @change(ptr, ptr)\ndeclare void @keep(ptr)\n"
      "define i1 @f(ptr nonnull align 8 dereferenceable(8) %p, i1 %which, "
      "i64 %some) {\nentry:\n  %a = alloca i64, align 8\n  %b = alloca i64, "
      "align 8\n"
      "  %c = alloca [2 x i64], align 8\n"
      "  %d = getelementptr inbounds i8, ptr %c, i64 8\n"
      "  %either = select i1 %which, ptr %a, ptr %b\n"
      "  %past = getelementptr i8, ptr %a, i64 8\n"
      "  %beyond = getelementptr i8, ptr %a, i64 %some\n"
      "  call void @keep(ptr %a)\n  store i64 1, ptr %p, align 8\n"
      "  store i64 1, ptr %a, align 8\n  store i64 1, ptr %b, align 8\n"
      "  store i64 1, ptr %c, align 8\n  store i64 1, ptr %d, align 8\n"
      "  call void @change(ptr ",
      given, ")\n  %n = load i64, ptr ", claim,
      ", align 8\n  %one = icmp eq i64 %n, 1\n  ret i1 %one\n}\n");
  std::string spec =
      absl::StrCat("true f\ntrusted change\ntrusted keep\n", more);
  ASSERT_OK_AND_ASSIGN(Report report, ProveText(program, spec));
  if (is_proven) {
    EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  } else {
    EXPECT_THAT(FailuresOf(report), AllOf(HasSubstr("the results differ"),
                                          Not(HasSubstr("no answer"))));
  }
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, ChangesTest,
    testing::Values(
        // It was given `%a` before, and may have kept it.
        Changes{"", "%b, ptr %b", "%a", false},
        Changes{"changes_nothing change", "%a, ptr %b", "%a", true},
        Changes{"changes_nothing change", "%a, ptr %b", "%p", true},
        Changes{"changes_only change 0", "%a, ptr %b", "%b", true},
        Changes{"changes_only change 0", "%a, ptr %b", "%p", true},
        Changes{"changes_only change 0", "%a, ptr %b", "%a", false},
        // Of a variable it may change more than what is at the address.
        Changes{"changes_only change 0", "%d, ptr %b", "%c", false},
        // But not if it is said how many bytes that is.
        Changes{"changes_only change 0:8", "%d, ptr %b", "%c", true},
        Changes{"changes_only change 0:8", "%c, ptr %b", "%d", true},
        Changes{"changes_only change 0:8", "%d, ptr %b", "%d", false},
        Changes{"changes_only change 0:9", "%c, ptr %b", "%d", false},
        Changes{"changes_only change 0:16", "%c, ptr %b", "%d", false},
        Changes{"changes_only change 0:16", "%c, ptr %b", "%a", true},
        // These do not all fit behind the address.
        Changes{"changes_only change 0:9", "%d, ptr %b", "%a", false},
        Changes{"changes_only change 0:17", "%c, ptr %b", "%a", false},
        // The address may be that of more than one, or of what a caller has.
        Changes{"changes_only change 0", "%either, ptr %b", "%a", false},
        Changes{"changes_only change 0", "%either, ptr %b", "%b", false},
        Changes{"changes_only change 0", "%p, ptr %b", "%p", false},
        // Behind `%a`, which may be where `%b` is, or anywhere.
        Changes{"changes_only change 0", "%past, ptr %b", "%b", false},
        Changes{"changes_only change 0", "%beyond, ptr %b", "%b", false},
        Changes{"changes_only change 0", "%beyond, ptr %b", "%a", false},
        // What it is not given may be any address.
        Changes{"changes_only change 1", "%a", "%a", false},
        Changes{"changes_only change 1", "%a, ptr %b", "%a", true},
        Changes{"changes_only change 1", "%a, ptr %b", "%b", false},
        Changes{"changes_only change 0 1", "%a, ptr %b", "%b", false}));

// As a struct of three chars, which a function returns in a register.
TEST(PropertyTest, AnIntegerOfThreeBytesIsInNoFourth) {
  auto claims = [](std::string_view more) {
    return ProveText(
        absl::StrCat("define i1 @f() {\nentry:\n  %a = alloca i32, align 4\n"
                     "  store i32 -1, ptr %a, align 4\n"
                     "  store i24 5, ptr %a, align 4\n",
                     more, "  ret i1 %same\n}\n"),
        "true f");
  };
  constexpr std::string_view kAll =
      "  %n = load i32, ptr %a, align 4\n  %same = icmp eq i32 %n, ";
  constexpr std::string_view kThree =
      "  %n = load i24, ptr %a, align 4\n  %same = icmp eq i24 %n, ";
  ASSERT_OK_AND_ASSIGN(Report report,
                       claims(absl::StrCat(kAll, "-16777211\n")));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  ASSERT_OK_AND_ASSIGN(report, claims(absl::StrCat(kThree, "5\n")));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  ASSERT_OK_AND_ASSIGN(report, claims(absl::StrCat(kAll, "5\n")));
  EXPECT_THAT(FailuresOf(report), HasSubstr("the results differ"));
}

TEST(PropertyTest, WhatACallChangesIsListed) {
  struct Listed {
    std::string_view line;
    std::string_view assumed;
  };
  for (auto [line, assumed] :
       {Listed{.line = "changes_nothing changes",
               .assumed = "changes changes no memory"},
        Listed{.line = "changes_only changes 0",
               .assumed = "changes changes only what is at its parameters 0"},
        Listed{
            .line = "changes_only changes 0:8",
            .assumed = "changes changes only what is at its parameters 0:8"}}) {
    ASSERT_OK_AND_ASSIGN(
        Report report,
        ProveText(kTrusts,
                  absl::StrCat("true keeps\ntrusted changes\n", line)));
    EXPECT_THAT(AssumedOf(report), Contains(assumed));
  }
}

// `@is_other` takes what `@find` returns, and then `%any` where the call is.
TEST(PropertyTest, APredicateOfACallTakesMoreOfTheCallerByName) {
  auto claims = [](std::string_view of) {
    return ProveText(
        absl::StrCat(
            "declare i64 @find()\n"
            "define i1 @is_other(i64 %found, i64 %any) {\nentry:\n"
            "  %is = icmp ne i64 %found, %any\n  ret i1 %is\n}\n"
            "define i1 @f(i64 %n, i64 %other) {\nentry:\n"
            "  %any = alloca i64, align 8\n  store i64 %n, ptr %any, align 8\n"
            "  %found = call i64 @find()\n"
            "  store i64 %other, ptr %any, align 8\n"
            "  %late = load i64, ptr %any, align 8\n"
            "  %is = icmp ne i64 %found, ",
            of, "\n  ret i1 %is\n}\n"),
        "true f\ntrusted find is_other");
  };
  ASSERT_OK_AND_ASSIGN(Report report, claims("%n"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  // Nothing is said of what is there later on.
  for (std::string_view of : {"%other", "%late"}) {
    ASSERT_OK_AND_ASSIGN(report, claims(of));
    EXPECT_THAT(FailuresOf(report), HasSubstr("the results differ")) << of;
  }
}

// What has an address is not proven for that: only what is asked is.
TEST(PropertyTest, WhatIsNotAskedIsNotProven) {
  constexpr std::string_view kHasAnAddress =
      "@called = global ptr @other\n"
      "define i1 @other(i64 %n) {\nentry:\n  ret i1 false\n}\n"
      "define i1 @f() {\nentry:\n  %p = load ptr, ptr @called, align 8\n"
      "  %is_there = icmp eq ptr %p, %p\n  ret i1 %is_there\n}\n";
  ASSERT_OK_AND_ASSIGN(Report report, ProveText(kHasAnAddress, "true f"));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  EXPECT_THAT(report.functions, SizeIs(1));
}

// No proof: tried none, as this asks Z3 about a program of many blocks.
TEST(PropertyTest, TheFailureThatIsAskedForIsSaidAfterManyOthers) {
  constexpr int kOthers = 25;  // chosen: more than a report lists.
  std::string program = "define i1 @f(i64 %a) {\nentry:\n  br label %b0\n";
  for (int i = 0; i < kOthers; ++i) {
    absl::StrAppend(&program, "b", i, ":\n  %s", i, " = lshr i64 %a, ", i,
                    "\n  %q", i, " = udiv i64 9, %s", i, "\n  br label %b",
                    i + 1, "\n");
  }
  absl::StrAppend(&program, "b", kOthers,
                  ":\n  %c = icmp ult i64 %a, 99\n  ret i1 %c\n}\n");
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("true f"));
  CompareOptions until = {.all_failures = false, .until = "the results differ"};
  Solver solver(Z3_PATH);
  ASSERT_OK_AND_ASSIGN(Report report, Prove(program, spec, solver, until));
  ASSERT_THAT(report.functions, SizeIs(1));
  const std::vector<std::string> &said = report.functions[0].failures;
  EXPECT_THAT(said, SizeIs(21));
  EXPECT_THAT(said.back(), HasSubstr("the results differ"));
  // The same of each claim, where all are asked for.
  ASSERT_OK_AND_ASSIGN(
      report, Prove(program, spec, solver, {.until = "the results differ"}));
  ASSERT_THAT(report.functions, SizeIs(1));
  EXPECT_THAT(report.functions[0].failures, SizeIs(21));
  EXPECT_THAT(report.functions[0].failures.back(),
              HasSubstr("the results differ"));
  // Without an answer there is no case, so it goes on.
  NoSolver none;
  ASSERT_OK_AND_ASSIGN(report, Prove(program, spec, none, until));
  ASSERT_THAT(report.functions, SizeIs(1));
  EXPECT_THAT(report.functions[0].failures, SizeIs(20));
  EXPECT_THAT(report.functions[0].failures, Each(HasSubstr("no answer")));
}

// A call of a function with a loop, where `%ok` says that it is allowed, and
// `%leaves` where the loop ends, with `%at`: 0, 2, 4 and so on.
struct Call {
  std::string_view name;
  std::string_view is_allowed;
  std::string_view leaves;
  std::string_view found;  // or nothing, if it is proven that none comes back
};

constexpr std::string_view kComesBack = "the results differ";
constexpr std::string_view kIsLeft = "more than 2 turns of a loop";

class FromEntryTest : public testing::TestWithParam<Call> {};

// What is so where the loop begins may be so of no call, so a case that is
// found from there shows none.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(FromEntryTest, ACaseIsACall) {
  // The loop is in what is called, or in what that calls.
  for (std::string_view called : {"loops", "calls"}) {
    std::string program = absl::StrCat(
        "define void @loops(i64 %n) {\nentry:\n  %i = alloca i64, align 8\n"
        "  store i64 0, ptr %i, align 8\n  br label %head\nhead:\n"
        "  %at = load i64, ptr %i, align 8\n  %leaves = ",
        GetParam().leaves,
        "\n  br i1 %leaves, label %done, label %turn\nturn:\n"
        "  %next = add i64 %at, 2\n  store i64 %next, ptr %i, align 8\n"
        "  br label %head\ndone:\n  ret void\n}\n"
        "define void @calls(i64 %n) {\nentry:\n  call void @loops(i64 %n)\n"
        "  ret void\n}\n"
        "define i1 @f(i64 %n) {\nentry:\n  %odd = and i64 %n, 1\n  %ok = ",
        GetParam().is_allowed,
        "\n  br i1 %ok, label %called, label %not\nnot:\n  ret i1 true\n"
        "called:\n  call void @",
        called, "(i64 %n)\n  ret i1 false\n}\n");
    ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("true f\nfrom_entry f"));
    Solver solver(Z3_PATH);
    ASSERT_OK_AND_ASSIGN(Report report, Prove(program, spec, solver,
                                              {.all_failures = false,
                                               .until = "the results differ"}));
    EXPECT_EQ(report.same(), GetParam().found.empty()) << called;
    std::string found = FailuresOf(report);
    EXPECT_THAT(found, HasSubstr(GetParam().found)) << called;
    EXPECT_EQ(absl::StrContains(found, kComesBack),
              GetParam().found == kComesBack)
        << called << "\n"
        << found;
  }
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, FromEntryTest,
    testing::Values(Call{"OfAnyLength", "icmp eq i64 %odd, 0",
                         "icmp uge i64 %at, %n", kComesBack},
                    Call{"AfterTwoTurns", "icmp eq i64 %odd, 0",
                         "icmp eq i64 %at, 4", kComesBack},
                    // It may come back, but that is further than it is looked.
                    Call{"AfterThreeTurns", "icmp eq i64 %odd, 0",
                         "icmp eq i64 %at, 6", kIsLeft},
                    Call{"NeverLeft", "icmp eq i64 %odd, 0",
                         "icmp eq i64 %at, 1", kIsLeft},
                    Call{"NoneIsAllowed", "icmp eq i64 %odd, 2",
                         "icmp uge i64 %at, %n", ""}),
    [](const auto &call) { return std::string(call.param.name); });

struct Asks {
  std::string name;
  std::string program;
  std::string_view lines;  // its specification
};

std::vector<Asks> ProgramsThatAsk() {
  std::string leaves_most =
      "declare void @change(ptr)\ndefine i1 @f(i64 %a) {\nentry:\n"
      "  %v = alloca i64, align 8\n"
      "  %p = getelementptr i8, ptr %v, i64 %a\n"
      "  call void @change(ptr %p)\n  ret i1 true\n}\n";
  std::string may_be_false =
      "define i1 @few(i64 %a) {\nentry:\n"
      "  %small = icmp ult i64 %a, 9\n  ret i1 %small\n}\n"
      "define i1 @f(i64 %a) {\nentry:\n"
      "  %small = icmp ult i64 %a, 3\n"
      "  br i1 %small, label %yes, label %no\n"
      "yes:\n  ret i1 true\n"
      "no:\n  ret i1 false\n}\n";
  std::string counts = CountsBy(kByOne);
  std::string uses_objects =
      "@kept = global ptr null\n"
      "@global = global [2 x i32] zeroinitializer, align 4\n"
      "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
      "declare i1 @bedrock_has_object(ptr, i64)\n"
      "define i1 @there(ptr %p) {\nentry:\n"
      "  %is = call i1 @bedrock_has_object(ptr %p, i64 8)\n  ret i1 %is\n}\n"
      "define void @g(ptr %p) {\nentry:\n  ret void\n}\n"
      "define void @h(ptr align 4 %p) {\nentry:\n  ret void\n}\n"
      "define i1 @f(ptr align 4 dereferenceable(16) %p, i64 %n) {\nentry:\n"
      "  %v = alloca i64, align 8\n  %i = and i64 %n, 1\n"
      "  %in = getelementptr i32, ptr @global, i64 %i\n"
      "  %a = load i32, ptr %in, align 4\n"
      "  %q = getelementptr i64, ptr %p, i64 %i\n"
      "  %b = load i32, ptr %q, align 4\n"
      "  %w = load i128, ptr %q, align 4\n"
      "  call void @h(ptr align 4 %q)\n"
      "  %c = icmp eq i64 %i, 0\n  %m = mul nsw i64 %i, 8\n"
      "  call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %q, i64 4, i1 false)\n"
      "  %r = select i1 %c, ptr %p, ptr %q\n"
      "  %d = load i32, ptr %r, align 4\n"
      "  call void @g(ptr %q)\n  call void @g(ptr %v)\n"
      "  %k = load ptr, ptr @kept, align 8\n"
      "  %is = icmp eq ptr %k, %v\n"
      "  br i1 %is, label %yes, label %no\nyes:\n"
      "  %at = getelementptr i8, ptr %k, i64 %i\n"
      "  %e = load i32, ptr %at, align 4\n  ret i1 true\nno:\n"
      "  %t = load i8, ptr %p, align 1, !range !0\n"
      "  ret i1 true\n}\n!0 = !{i8 0, i8 2}\n";
  std::string stands_in =
      TextOf({.name = {},
              .stand_in = kAnyLess,
              .claim = "  %r = call i64 @g(ptr %v, i64 7)\n  ret i1 true\n"});
  std::string says_no =
      TextOf({.name = {},
              .stand_in = kSaysNo,
              .claim = "  %r = call i64 @g(ptr %v, i64 7)\n  ret i1 true\n"});
  std::string needs =
      TextOf({.name = {},
              .stand_in = kNeedsEight,
              .claim = "  %r = call i64 @g(ptr %v, i64 %n)\n  ret i1 true\n"});
  constexpr std::string_view kFew = "true f\nrequires f few";
  constexpr std::string_view kOverG = "true f\nstand_in g";
  return {{.name = "Adds",
           .program = Program("  %b = add nsw i64 %a, 9\n"),
           .lines = kFew},
          {.name = "Copies", .program = CopiesAString(), .lines = kFew},
          {.name = "MayBeFalse", .program = may_be_false, .lines = kFew},
          {.name = "Trusts",
           .program = std::string(kTrusts),
           .lines = "true f\ntrue comes_to_none\ntrusted odd more never"},
          {.name = "LeavesMost",
           .program = leaves_most,
           .lines = "true f\ntrusted change\nchanges_only change 0"},
          {.name = "Counts",
           .program = counts,
           .lines = "true f\nends f left loop"},
          {.name = "UsesObjects",
           .program = uses_objects,
           .lines = "true f\ntrusted g\nrequires g there"},
          {.name = "MovesByOne",
           .program = "declare i1 @bedrock_has_object(ptr, i64)\n"
                      "define i1 @f(ptr %p, i64 %n) {\nentry:\n"
                      "  %many = icmp ugt i64 %n, 99\n"
                      "  %is = call i1 @bedrock_has_object(ptr %p, i64 %n)\n"
                      "  %either = or i1 %many, %is\n"
                      "  br i1 %either, label %there, label %other\nthere:\n"
                      "  %q = getelementptr inbounds i8, ptr %p, i64 %n\n"
                      "  ret i1 true\nother:\n  ret i1 true\n}\n",
           .lines = "true f"},
          {.name = "StandsIn", .program = stands_in, .lines = kOverG},
          {.name = "SaysNo", .program = says_no, .lines = kOverG},
          {.name = "Needs", .program = needs, .lines = kOverG}};
}

class NoAnswerTest : public testing::TestWithParam<Asks> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(NoAnswerTest, NoProofGoesOnWithoutAnAnswer) {
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec(GetParam().lines));
  absl::Status status = absl::InternalError("not run");
  for (int left = 0; !status.ok(); ++left) {
    FailingSolver solver(left);
    status = Prove(GetParam().program, spec, solver, {}).status();
    if (!status.ok()) {
      EXPECT_THAT(absl::StrCat(status), HasSubstr("no solver"));
    } else {
      // It needs as many as it asks for, not one less.
      EXPECT_EQ(solver.left(), 0);
    }
  }
}

// Each on its own, as with ThreadSanitizer all of them take a minute.
// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(All, NoAnswerTest,
                         testing::ValuesIn(ProgramsThatAsk()),
                         [](const auto &param) {
                           return std::string(param.param.name);
                         });

// h has an address that is called as the member is, `unique`.
constexpr std::string_view kNames = R"(
define void @g() {
entry:
  what
}
define i1 @small(i64 %unique) {
entry:
  %is = icmp ult i64 %unique, 5
  ret i1 %is
}
define i1 @small_of_two(i64 %of_two_calls__unique) {
entry:
  %is = icmp ult i64 %of_two_calls__unique, 5
  ret i1 %is
}
define i1 @small_of_has(i64 %has__unique) {
entry:
  %is = icmp ult i64 %has__unique, 5
  ret i1 %is
}
define i1 @small_of_either(i64 %has_another__unique) {
entry:
  %is = icmp ult i64 %has_another__unique, 5
  ret i1 %is
}
define i1 @returned(i64 %retval) {
entry:
  %is = icmp ult i64 %retval, 5
  ret i1 %is
}
define i64 @h(ptr %p) {
entry:
  %retval = alloca i64
  %unique = getelementptr i8, ptr %p, i64 8
  %n = ptrtoint ptr %unique to i64
  call void @g()
  ret i64 %n
}
define i64 @has(i64 %unique, ptr %p) {
entry:
  %n = call i64 @h(ptr %p)
  ret i64 %n
}
define i64 @holds_one(ptr %p) {
entry:
  %unique = alloca i64
  %n = load i64, ptr %p
  store i64 %n, ptr %unique
  call void @g()
  ret i64 %n
}
define i1 @f(ptr %p) {
entry:
  %n = call i64 @h(ptr %p)
  ret i1 true
}
define i1 @of_result(ptr %p) {
entry:
  %unique = call i64 @h(ptr %p)
  ret i1 true
}
define i64 @has_another(i64 %unique) {
entry:
  %unique.addr = alloca i64
  %unique1 = alloca i64
  %unique_one = alloca i64
  store i64 %unique, ptr %unique.addr
  call void @g()
  ret i64 1
}
define i1 @of_either(i64 %n) {
entry:
  %one = call i64 @has_another(i64 %n)
  ret i1 true
}
define i1 @of_two(i64 %unique, ptr %p) {
entry:
  %n = call i64 @has(i64 %unique, ptr %p)
  ret i1 true
}
define i1 @of_two_calls(i64 %unique, ptr %p, i64 %other) {
entry:
  %n = call i64 @has(i64 %other, ptr %p)
  %is = icmp ult i64 %unique, 5
  ret i1 %is
}
define i1 @of_parameter(i64 %unique, ptr %p) {
entry:
  %n = call i64 @h(ptr %p)
  %is = icmp ult i64 %unique, 5
  ret i1 %is
}
define i1 @of_address(i64 %unique, ptr %p) {
entry:
  %n = call i64 @h(ptr %p)
  %is = icmp ult i64 %n, 5
  ret i1 %is
}
define i1 @of_variable(i64 %unique, ptr %p) {
entry:
  %n = call i64 @holds_one(ptr %p)
  %is = icmp ult i64 %n, 5
  ret i1 %is
}
)";

TEST(PropertyTest, APredicateIsOfAVariableAndNotOfARegisterOfItsName) {
  auto failures_of = [](std::string_view claim,
                        std::string_view small =
                            "small") -> absl::StatusOr<std::string> {
    ASSIGN_OR_RETURN(
        Report report,
        ProveText(kNames, absl::StrCat("true ", claim, "\ntrusted g ", small,
                                       "\nchanges_nothing g")));
    return FailuresOf(report);
  };
  EXPECT_THAT(failures_of("of_parameter"), IsOkAndHolds(Not(HasSubstr(":"))));
  EXPECT_THAT(failures_of("of_address"),
              IsOkAndHolds(HasSubstr("the results differ")));
  // What the function itself has is nearer than what its caller has.
  EXPECT_THAT(failures_of("of_variable"), IsOkAndHolds(Not(HasSubstr(":"))));
  // Where two callers have one, it is that of the function that is named.
  EXPECT_THAT(failures_of("of_two_calls", "small_of_two"),
              IsOkAndHolds(Not(HasSubstr(":"))));
  EXPECT_THAT(failures_of("of_two_calls", "small_of_has"),
              IsOkAndHolds(HasSubstr("the results differ")));
}

// A text that reads eight bytes, and C in its place.
TEST(PropertyTest, AssemblyDoesWhatStandsInForIt) {
  constexpr std::string_view kProgram = R"(
define i64 @bedrock_assembly_get(ptr %p) {
entry:
  %r = call i64 asm "movq $1,$0", "=r,*m"(ptr elementtype(i64) %p)
  ret i64 %r
}
define i64 @bedrock_stand_in_get(ptr %p) {
entry:
  %r = load i64, ptr %p
  ret i64 %r
}
define i1 @is(i64 %wanted) {
entry:
  %v = alloca i64, align 8
  store i64 4, ptr %v
  %r = call i64 asm "movq $1,$0", "=r,*m"(ptr elementtype(i64) %v)
  %is = icmp eq i64 %r, %wanted
  ret i1 %is
}
define i1 @four() {
entry:
  %is = call i1 @is(i64 4)
  ret i1 %is
}
define i1 @five() {
entry:
  %is = call i1 @is(i64 5)
  ret i1 %is
}
define i1 @none() {
entry:
  ret i1 true
}
)";
  ASSERT_OK_AND_ASSIGN(Report four,
                       ProveText(kProgram, "true four\nassembly get"));
  EXPECT_TRUE(four.same());
  EXPECT_THAT(four.pairs(), testing::ElementsAre("assembly get"));
  ASSERT_OK_AND_ASSIGN(Report five,
                       ProveText(kProgram, "true five\nassembly get"));
  EXPECT_FALSE(five.same());
  // Proven twice, each over its own.
  ASSERT_OK_AND_ASSIGN(
      Report proven,
      ProveText(absl::StrCat(kProgram, "\n; by crux: assembly get over cpu x",
                             "\n; by crux: assembly get over cpu y\n"),
                "true four\nassembly get"));
  EXPECT_TRUE(proven.same());
  EXPECT_THAT(proven.pairs(), testing::ElementsAre("cpu x", "cpu y"));
  EXPECT_THAT(AssumedOf(proven),
              Contains(HasSubstr("its text does, over cpu x, cpu y")));
  // Without the line nothing is known of what the text gives back.
  ASSERT_OK_AND_ASSIGN(Report unknown, ProveText(kProgram, "true four"));
  EXPECT_FALSE(unknown.same());
  // What no claim comes to is not taken for granted.
  ASSERT_OK_AND_ASSIGN(Report none,
                       ProveText(kProgram, "true none\nassembly get"));
  EXPECT_THAT(none.pairs(), testing::IsEmpty());
}

// What a call outside can't change is as before: a constant, and a variable
// whose address it can't know.
struct Left {
  std::string_view name;
  std::string_view is_read;  // before the call and after it
  std::string_view failure = {};
  std::string_view body = "  call void @outside()\n";
};

class LeftTest : public testing::TestWithParam<Left> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(LeftTest, IsAsBeforeIfItCantChange) {
  std::string program = absl::StrCat(
      "@number = external constant i32\n"
      "@numbers = external constant [10 x i32]\n"
      "@count = external global i32\n"
      "declare void @outside()\n"
      "declare void @takes(ptr)\n"
      "declare void @may_keep(ptr)\n"
      "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
      "define i1 @f(ptr %p, i64 %i) {\nentry:\n"
      "  %kept = alloca i32\n"
      "  store i32 0, ptr %kept\n"
      "  call void @may_keep(ptr %kept)\n"
      "  %v = alloca [10 x i32]\n"
      "  call void @takes(ptr %v)\n"
      "  call void @llvm.memcpy.p0.p0.i64("
      "ptr %v, ptr @numbers, i64 36, i1 false)\n"
      "  %few = and i64 %i, 3\n"
      "  %element = getelementptr inbounds i32, ptr @numbers, i64 %few\n"
      "  %a = load i32, ptr ",
      GetParam().is_read, "\n", GetParam().body, "  %b = load i32, ptr ",
      GetParam().is_read, "\n  %c = icmp eq i32 %a, %b\n  ret i1 %c\n}\n");
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(program, "true f\ntrusted takes\nkeeps_none takes"));
  EXPECT_EQ(report.same(), GetParam().failure.empty()) << GetParam().name;
  EXPECT_THAT(FailuresOf(report), HasSubstr(GetParam().failure))
      << GetParam().name;
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, LeftTest,
    testing::Values(
        Left{"Constant", "@number"}, Left{"Element", "%element"},
        Left{"LastElement",
             "getelementptr inbounds (i32, ptr @numbers, i64 9)"},
        Left{"AfterTwo", "@number", "",
             "  call void @outside()\n  call void @outside()\n"},
        // The program itself may have written to where a constant is.
        Left{"AfterAStore", "@number", "the results differ",
             "  call void @outside()\n  store i32 1, ptr %p\n"},
        Left{"AfterAStoreToAVariable", "@number", "",
             "  call void @outside()\n  store i32 1, ptr %v\n"},
        // Too long for some loads and stores, and not the whole variable, of
        // which each element is copied apart.
        Left{"AfterACopy", "%v", "",
             "  call void @outside()\n  call void @llvm.memcpy.p0.p0.i64("
             "ptr %v, ptr @numbers, i64 36, i1 false)\n"},
        Left{"Variable", "%v"},
        Left{"VariableAfterAStoreBeside", "%v", "",
             "  call void @outside()\n"
             "  %beside = getelementptr inbounds i32, ptr %v, i64 1\n"
             "  store i32 1, ptr %beside\n"},
        Left{"VariableThatIsGiven", "%v", "the results differ",
             "  call void @takes(ptr %v)\n"},
        Left{"VariableThatAnEarlierCallMayKeep", "%kept", "the results differ"},
        Left{"VariableInMemory", "%v", "the results differ",
             "  store ptr %v, ptr %p\n  call void @outside()\n"},
        Left{"VariableWhereAnyIsGiven", "%v", "the results differ",
             "  %d = sitofp i64 %i to double\n"
             "  %n = bitcast double %d to i64\n"
             "  %q = inttoptr i64 %n to ptr\n"
             "  call void @takes(ptr %q)\n"},
        Left{"VariableWhereAVolatileIsGiven", "%v", "",
             "  %q = load volatile ptr, ptr %p\n"
             "  call void @takes(ptr %q)\n"},
        // Another thread may have read it before it was written over.
        Left{"VariableThatAVolatileMayHave", "%v", "the results differ",
             "  store ptr %v, ptr %p\n  store ptr null, ptr %p\n"
             "  %q = load volatile ptr, ptr %p\n"
             "  call void @takes(ptr %q)\n"},
        // An address of any kind was there, and was written over.
        Left{"VariableThatAVolatileMayHaveOfAny", "%v", "the results differ",
             "  %d = sitofp i64 %i to double\n"
             "  %n = bitcast double %d to i64\n"
             "  store i64 %n, ptr %p\n  store i64 0, ptr %p\n"
             "  %q = load volatile ptr, ptr %p\n"
             "  call void @takes(ptr %q)\n"},
        Left{"GlobalVariable", "@count", "the results differ"},
        Left{"OfACaller", "%p", "the results differ"}));

// A variable whose address a volatile load may give on one way or turn, and not
// on another that has loaded as often.
struct Volatile {
  std::string_view name;
  std::string_view body;  // with a variable %x that has 1
  std::string_view failure = "the results differ";
};

class VolatileTest : public testing::TestWithParam<Volatile> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(VolatileTest, MayGiveWhatIsInTheMemoryByThen) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(absl::StrCat("define i1 @f(ptr %p, ptr %c, i1 %one) {\nentry:\n"
                             "  %x = alloca i64\n  store i64 1, ptr %x\n",
                             GetParam().body,
                             "end:\n  %a = load i64, ptr %x\n"
                             "  %r = icmp eq i64 %a, 1\n  ret i1 %r\n}\n"),
                "true f"));
  EXPECT_EQ(report.same(), GetParam().failure.empty())
      << GetParam().name << ": " << FailuresOf(report);
  EXPECT_THAT(FailuresOf(report), HasSubstr(GetParam().failure))
      << GetParam().name;
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, VolatileTest,
    testing::Values(
        Volatile{"OnALaterTurn",
                 "  br label %loop\nloop:\n"
                 "  %q = load volatile ptr, ptr %p\n  store i64 2, ptr %q\n"
                 "  store ptr %x, ptr %p\n"
                 "  %m = load volatile i8, ptr %c\n"
                 "  %more = trunc i8 %m to i1\n"
                 "  br i1 %more, label %loop, label %end\n"},
        Volatile{"OnTheSecondWay",
                 "  br i1 %one, label %not, label %has\n"
                 "has:\n  store ptr %x, ptr %p\n"
                 "  %q = load volatile ptr, ptr %p\n  store i64 2, ptr %q\n"
                 "  br label %end\n"
                 "not:\n  %s = load volatile ptr, ptr %p\n"
                 "  store i64 2, ptr %s\n  br label %end\n"},
        // It is proven, so the others fail for what they say.
        Volatile{"OnNone",
                 "  br i1 %one, label %other, label %not\n"
                 "other:\n  store ptr null, ptr %p\n"
                 "  %q = load volatile ptr, ptr %p\n  store i64 2, ptr %q\n"
                 "  br label %end\n"
                 "not:\n  %s = load volatile ptr, ptr %p\n"
                 "  store i64 2, ptr %s\n  br label %end\n",
                 ""}));

// A way that ends with a call, after which the program says that there is none.
struct Ends {
  std::string_view name;
  std::string_view stops;  // what is known of the function
  std::string_view failure = {};
  std::string_view call = "call void @stops()";
};

class EndsTest : public testing::TestWithParam<Ends> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(EndsTest, AWayEndsWithACallThatIsSaidNotToReturn) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(absl::StrCat(GetParam().stops,
                             "\nattributes #0 = { noreturn }\n"
                             "define i1 @f(i64 %a) {\nentry:\n"
                             "  %four = icmp uge i64 %a, 4\n"
                             "  br i1 %four, label %none, label %end\n"
                             "none:\n  ",
                             GetParam().call,
                             "\n  unreachable\nend:\n  ret i1 true\n}\n"),
                "true f"));
  EXPECT_EQ(report.same(), GetParam().failure.empty()) << GetParam().name;
  EXPECT_THAT(FailuresOf(report), HasSubstr(GetParam().failure))
      << GetParam().name;
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, EndsTest,
    testing::Values(Ends{"Declared", "declare void @stops() #0"},
                    Ends{"SaidAtTheCall", "declare void @stops()", "",
                         "call void @stops() #0"},
                    Ends{"MayReturn", "declare void @stops()",
                         "a way that is said to be none"},
                    // What is followed into is seen to return.
                    Ends{"Returns",
                         "define void @stops() #0 {\nentry:\n  ret void\n}",
                         "a way that is said to be none"},
                    Ends{"ReturnsByAPointer",
                         "define void @stops() {\nentry:\n  ret void\n}",
                         "a way that is said to be none",
                         "%p = select i1 true, ptr @stops, ptr @stops\n"
                         "  call void %p() #0"},
                    Ends{"ByAPointer", "@stop = external global ptr",
                         "a way that is said to be none",
                         "%p = load ptr, ptr @stop\n  call void %p()"},
                    Ends{"IsNoCall", "declare void @stops() #0",
                         "a way that is said to be none",
                         "%b = add i64 %a, 1"}));

// `g`, and a call of it by address.
struct Passing {
  std::string_view name;
  std::string_view function;
  std::string_view call;
  bool is_alike = false;
};

class PassingTest : public testing::TestWithParam<Passing> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PassingTest, IsFollowedIfItGivesWhatTheFunctionTakes) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(absl::StrCat("%struct.s = type { i64 }\n"
                             "%struct.t = type { i64 }\n"
                             "define ",
                             GetParam().function,
                             " {\nentry:\n  ret i8 1\n}\n"
                             "define i1 @f() {\nentry:\n"
                             "  %v = alloca %struct.s, align 16\n"
                             "  store i64 0, ptr %v\n"
                             "  %p = select i1 true, ptr @g, ptr @g\n"
                             "  %r = call ",
                             GetParam().call,
                             "\n  %c = icmp eq i8 %r, 1\n  ret i1 %c\n}\n"),
                "true f"));
  EXPECT_EQ(report.same(), GetParam().is_alike)
      << GetParam().name << ": " << FailuresOf(report);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, PassingTest,
    testing::Values(
        Passing{"Fast", "fastcc i8 @g()", "fastcc i8 %p()", true},
        Passing{"OnlyTheCallIsFast", "i8 @g()", "fastcc i8 %p()"},
        Passing{"OnlyTheFunctionIsFast", "fastcc i8 @g()", "i8 %p()"},
        Passing{"AnotherExtension", "zeroext i8 @g()", "signext i8 %p()"},
        Passing{"ByName", "fastcc i8 @g()", "i8 @g()"},
        Passing{"AnyNumber", "i8 @g(i8 %a, ...)", "i8 (i8, ...) %p(i8 1)",
                true},
        Passing{"OnlyTheCallHasAnyNumber", "i8 @g(i8 %a)",
                "i8 (i8, ...) %p(i8 1)"},
        Passing{"OnlyTheFunctionHasAnyNumber", "i8 @g(i8 %a, ...)",
                "i8 %p(i8 1)"},
        // It says what is so of the address, and not where it is.
        Passing{"SaysMore", "i8 @g(ptr nonnull align 8 %a)", "i8 %p(ptr %v)",
                true},
        Passing{"Copy", "i8 @g(ptr byval(%struct.s) align 8 %a)",
                "i8 %p(ptr byval(%struct.t) align 8 %v)", true},
        Passing{"CopyElsewhere", "i8 @g(ptr byval(%struct.s) align 8 %a)",
                "i8 %p(ptr byval(%struct.s) align 16 %v)"},
        Passing{"InARegister", "i8 @g(i64 inreg %a)", "i8 %p(i64 1)"}),
    [](const auto &passing) { return std::string(passing.param.name); });

// The result of an assembly of which clang says that it is 0 or 1.
struct Flag {
  std::string_view name;
  std::string_view type;
  std::string_view constraints;
  std::string_view result;
  std::string_view failure = {};
};

class FlagTest : public testing::TestWithParam<Flag> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(FlagTest, AFlagThatAnAssemblyGivesIsZeroOrOne) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(absl::StrCat("declare void @llvm.assume(i1)\n"
                             "define i1 @f() {\nentry:\n  %a = call ",
                             GetParam().type, " asm \"decl %eax\", \"",
                             GetParam().constraints,
                             "\"()\n  %b = ", GetParam().result,
                             "\n  %c = icmp ult i8 %b, 2\n"
                             "  call void @llvm.assume(i1 %c)\n"
                             "  ret i1 true\n}\n"),
                "true f"));
  EXPECT_EQ(report.same(), GetParam().failure.empty()) << GetParam().name;
  EXPECT_THAT(FailuresOf(report), HasSubstr(GetParam().failure))
      << GetParam().name;
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, FlagTest,
    testing::Values(Flag{"Alone", "i8", "={@cce},~{memory}", "add i8 %a, 0"},
                    Flag{"SecondOfTwo", "{ i8, i8 }", "=&r,={@ccz}",
                         "extractvalue { i8, i8 } %a, 1"},
                    Flag{"FirstOfTwo", "{ i8, i8 }", "={@ccz},=r",
                         "extractvalue { i8, i8 } %a, 0"},
                    Flag{"TheOtherOfTwo", "{ i8, i8 }", "=r,={@ccz}",
                         "extractvalue { i8, i8 } %a, 0", "an assumption"},
                    // What is written to memory is no result.
                    Flag{"AfterMemory", "{ i8, i8 }", "=*m,=r,={@ccz}",
                         "extractvalue { i8, i8 } %a, 1"},
                    Flag{"ARegister", "i8", "={ax},~{cc}", "add i8 %a, 0",
                         "an assumption"},
                    // All would hold after a bit that is less than 0.
                    Flag{"ABit", "i1", "={@cce}", "select i1 %a, i8 2, i8 3",
                         "an assumption"}));

// A predicate at a loop that names a variable as a bool.
struct Named {
  std::string_view name;
  std::string_view type;
  std::string_view set;
  std::string_view failure = {};
  std::string_view parameter = "i1 zeroext";
  std::string_view body = "ret i1 %done";
  std::string_view variable = {};  // its type, if not that of its member
};

class NamedTest : public testing::TestWithParam<Named> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(NamedTest, ABoolInMemoryIsGivenToAPredicate) {
  std::string type(GetParam().type);
  std::string_view variable =
      GetParam().variable.empty() ? GetParam().type : GetParam().variable;
  absl::StatusOr<Report> report =
      ProveText(absl::StrCat("declare i1 @outside()\n"
                             "define i1 @is_done(",
                             GetParam().parameter, " %done) {\nentry:\n  ",
                             GetParam().body,
                             "\n}\n"
                             "define i1 @f() {\nentry:\n  %done = alloca ",
                             variable, "\n  store ", type, " ", GetParam().set,
                             ", ptr %done\n  br label %loop\nloop:\n"
                             "  %more = call i1 @outside()\n"
                             "  br i1 %more, label %loop, label %end\nend:\n"
                             "  %a = load ",
                             type, ", ptr %done\n  %b = icmp ne ", type,
                             " %a, 0\n  ret i1 %b\n}\n"),
                "true f\nholds f is_done loop");
  std::string why =
      report.ok() ? FailuresOf(*report) : absl::StrCat(report.status());
  EXPECT_EQ(report.ok() && report->same(), GetParam().failure.empty())
      << GetParam().name << ": " << why;
  EXPECT_THAT(why, HasSubstr(GetParam().failure)) << GetParam().name;
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, NamedTest,
    testing::Values(
        Named{"True", "i8", "1"},
        // A char, which C makes true.
        Named{"NotZero", "i8", "2"},
        Named{"False", "i8", "0", "is_done does not hold"},
        Named{"AnInt", "i32", "1", "done has another type in is_done"},
        Named{"AChar", "i8", "1", "", "i8 zeroext",
              "%a = icmp eq i8 %done, 1\n  ret i1 %a"},
        Named{"AnotherChar", "i8", "2", "is_done does not hold", "i8 zeroext",
              "%a = icmp eq i8 %done, 1\n  ret i1 %a"},
        Named{"AMember", "i8", "1", "", "ptr",
              "%a = load i8, ptr %done\n  %b = icmp eq i8 %a, 1\n"
              "  ret i1 %b",
              "{ i8 }"}));

// A copy of a constant that is given on behind a loop.
struct KeptInALoop {
  std::string_view name;
  std::string_view turn;
  std::string_view failure = {};
  std::string_view more_types = {};  // of the constant
  std::string_view more = {};
  std::string_view before = {};  // the loop
};

class KeptInALoopTest : public testing::TestWithParam<KeptInALoop> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(KeptInALoopTest, ACopyThatNothingWritesIsAsBefore) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(
          absl::StrCat(
              "%struct.pair = type { i64, i64", GetParam().more_types,
              " }\n@pair = internal constant %struct.pair { i64 8, i64 9",
              GetParam().more,
              " }\n"
              "declare i1 @outside()\n"
              "declare i64 @index()\n"
              "declare i1 @takes(ptr)\n"
              "declare ptr @another()\n"
              "define i1 @is_eight(ptr byval(%struct.pair) align 8 %p) {\n"
              "entry:\n  %a = load i64, ptr %p\n  %b = icmp eq i64 %a, 8\n"
              "  ret i1 %b\n}\n"
              "define i1 @g(ptr byval(%struct.pair) align 8 %p) {\nentry:\n",
              GetParam().before, "  br label %loop\nloop:\n  ", GetParam().turn,
              "\n  br i1 %more, label %loop, label %end\nend:\n"
              "  %a = call i1 @is_eight(ptr byval(%struct.pair) align 8 %p)\n"
              "  ret i1 %a\n}\n"
              "define i1 @f() {\nentry:\n"
              "  %a = call i1 @g(ptr byval(%struct.pair) align 8 @pair)\n"
              "  ret i1 %a\n}\n"),
          "true f"));
  EXPECT_EQ(report.same(), GetParam().failure.empty())
      << GetParam().name << ": " << FailuresOf(report);
  EXPECT_THAT(FailuresOf(report), HasSubstr(GetParam().failure))
      << GetParam().name;
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, KeptInALoopTest,
    testing::Values(
        KeptInALoop{"Left", "%more = call i1 @outside()"},
        // Too long for some loads and stores.
        KeptInALoop{"Long", "%more = call i1 @outside()", "", ", [4 x i64]",
                    ", [4 x i64] zeroinitializer"},
        KeptInALoop{"AnyElement", "%more = call i1 @outside()",
                    "the results differ", "", "",
                    "  %i = call i64 @index()\n"
                    "  %one = and i64 %i, 1\n"
                    "  %at = getelementptr i64, ptr @pair, i64 %one\n"
                    "  %e = load i64, ptr %at\n"
                    "  store i64 %e, ptr %p\n"},
        KeptInALoop{"GivenWhatAVariableHas",
                    "%at = phi ptr [ null, %entry ], [ %next, %loop ]\n"
                    "  %more = call i1 @takes(ptr %at)\n"
                    "  %next = call ptr @another()"},
        KeptInALoop{"GivenOnceByAVariable",
                    "%at = phi ptr [ %p, %entry ], [ %next, %loop ]\n"
                    "  %more = call i1 @takes(ptr %at)\n"
                    "  %next = call ptr @another()",
                    "the results differ"},
        KeptInALoop{"Given", "%more = call i1 @takes(ptr %p)",
                    "the results differ"},
        KeptInALoop{"Written",
                    "%more = call i1 @outside()\n  store i64 9, ptr %p",
                    "the results differ"}));

// What a loop leaves as it is, in a variable: what is made of the parameters.
struct Made {
  std::string_view name;
  std::string_view made;  // of %a and %p, before the loop
  std::string_view failure = {};
  std::string_view turn = {};
};

class MadeTest : public testing::TestWithParam<Made> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(MadeTest, WhatALoopLeavesIsAsBefore) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(absl::StrCat("declare i1 @outside()\n"
                             "define i1 @f(i8 %a, ptr %p) {\nentry:\n"
                             "  %v = alloca i8\n  ",
                             GetParam().made,
                             "\n  store i8 %made, ptr %v\n"
                             "  br label %loop\nloop:\n",
                             GetParam().turn,
                             "  %more = call i1 @outside()\n"
                             "  br i1 %more, label %loop, label %end\nend:\n"
                             "  %b = load i8, ptr %v\n"
                             "  %r = icmp ule i8 %b, 1\n  ret i1 %r\n}\n"),
                "true f"));
  EXPECT_EQ(report.same(), GetParam().failure.empty())
      << GetParam().name << ": " << FailuresOf(report);
  EXPECT_THAT(FailuresOf(report), HasSubstr(GetParam().failure))
      << GetParam().name;
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, MadeTest,
    testing::Values(
        Made{"OfAParameter", "%made = and i8 %a, 1"},
        Made{"OfWhatWasInTheMemory",
             "%m = load i8, ptr %p\n  %made = and i8 %m, 1",
             "the results differ"},
        Made{"OfOneTwice",
             "%low = icmp ult i8 %a, 7\n  %high = icmp ugt i8 %a, 3\n"
             "  %both = and i1 %low, %high\n  %made = zext i1 %both to i8"},
        Made{"OfAnyNumber", "%made = or i8 %a, 1", "the results differ"},
        Made{"Written", "%made = and i8 %a, 1", "the results differ",
             "  %n = load i8, ptr %v\n  %next = add i8 %n, 1\n"
             "  store i8 %next, ptr %v\n"}));

// What is known of the address that a function returns to.
struct Returns {
  std::string_view name;
  std::string_view body;
  std::string_view failure = {};
};

class ReturnsTest : public testing::TestWithParam<Returns> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(ReturnsTest, TheAddressIsOfTheCallAndOfNoVariable) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(absl::StrCat("declare ptr @llvm.returnaddress(i32)\n"
                             "declare void @takes(ptr)\n"
                             "define ptr @g() {\nentry:\n"
                             "  %a = call ptr @llvm.returnaddress(i32 0)\n"
                             "  ret ptr %a\n}\n"
                             "define i1 @f() {\nentry:\n  ",
                             GetParam().body, "\n  ret i1 %r\n}\n"),
                "true f"));
  EXPECT_EQ(report.same(), GetParam().failure.empty())
      << GetParam().name << ": " << FailuresOf(report);
  EXPECT_THAT(FailuresOf(report), HasSubstr(GetParam().failure))
      << GetParam().name;
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, ReturnsTest,
    testing::Values(
        Returns{"ReadTwice",
                "%a = call ptr @llvm.returnaddress(i32 0)\n"
                "  %b = call ptr @llvm.returnaddress(i32 0)\n"
                "  %r = icmp eq ptr %a, %b"},
        Returns{"OfTwoCalls",
                "%a = call ptr @g()\n  %b = call ptr @g()\n"
                "  %r = icmp eq ptr %a, %b",
                "the results differ"},
        Returns{"OfTwoFunctions",
                "%a = call ptr @g()\n"
                "  %b = call ptr @llvm.returnaddress(i32 0)\n"
                "  %r = icmp eq ptr %a, %b",
                "the results differ"},
        Returns{"NotZero", "%a = call ptr @g()\n  %r = icmp ne ptr %a, null",
                "the results differ"},
        Returns{"GivenToACall",
                "%x = alloca i32\n  store i32 1, ptr %x\n"
                "  call void @takes(ptr null)\n"
                "  %a = call ptr @g()\n  call void @takes(ptr %a)\n"
                "  %b = load i32, ptr %x\n  %r = icmp eq i32 %b, 1"},
        // LLVM gives any number for one that is further out.
        Returns{"OfTheCaller",
                "%a = call ptr @llvm.returnaddress(i32 1)\n"
                "  %r = icmp eq ptr %a, %a",
                "a call of llvm.returnaddress"}));

// What a function requires that is only declared, so that its parameters have
// no names.
struct Required {
  std::string_view name;
  std::string_view parameters;  // of the predicate
  std::string_view failure = {};
  std::string_view given = "i64 1, i64 2";
  std::string_view body = "%less = icmp ult i64 %a, %b";
};

class RequiredTest : public testing::TestWithParam<Required> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RequiredTest, APredicateTakesWhatADeclaredFunctionTakes) {
  absl::StatusOr<Report> report = ProveText(
      absl::StrCat("declare void @puts(i64, i64)\n"
                   "define i1 @is_less(",
                   GetParam().parameters, ") {\nentry:\n  ", GetParam().body,
                   "\n  ret i1 %less\n}\n"
                   "define i1 @f() {\nentry:\n  call void @puts(",
                   GetParam().given, ")\n  ret i1 true\n}\n"),
      "true f\nrequires puts is_less");
  std::string why = report.ok() ? FailuresOf(*report)
                                : std::string(absl::StrCat(report.status()));
  EXPECT_EQ(report.ok() && report->same(), GetParam().failure.empty())
      << GetParam().name << ": " << why;
  EXPECT_THAT(why, HasSubstr(GetParam().failure)) << GetParam().name;
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, RequiredTest,
    testing::Values(Required{"Kept", "i64 %a, i64 %b"},
                    Required{"Broken", "i64 %a, i64 %b",
                             "puts is not called as the specification says",
                             "i64 2, i64 1"},
                    Required{"OfMore", "i64 %a, i64 %b, i64 %c",
                             "is_less takes other than what puts is given"},
                    Required{"OfAnotherType", "i32 %a, i64 %b",
                             "is_less takes other than what puts is given",
                             "i64 1, i64 2", "%less = icmp ult i32 %a, 2"}));

struct Wrong {
  std::string_view spec;
  std::string_view why;
  std::string_view program = kCounts;
};

class WrongTest : public testing::TestWithParam<Wrong> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(WrongTest, IsAnError) {
  absl::StatusOr<Report> report =
      ProveText(GetParam().program, GetParam().spec);
  EXPECT_THAT(absl::StrCat(report.status()), HasSubstr(GetParam().why));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, WrongTest,
    testing::Values(
        Wrong{"true counts_all\nentry count", "either"},
        Wrong{"true count", "count is no property"},
        Wrong{"true nothing", "no function nothing"},
        Wrong{"true outside", "no function outside"},
        Wrong{"true nothing_returned", "it returns no bool"},
        Wrong{"true f", "the instruction what",
              "define i1 @f() {\nentry:\n  what\n}\n"},
        Wrong{"true f\nkeeps_none odd", "odd is not trusted", kTrusts},
        Wrong{"true f\nfrees_none odd", "odd is not trusted", kTrusts},
        Wrong{"true f\nowed changes", "no proof comes to changes", kTrusts},
        Wrong{"true f\nchanges_nothing odd", "odd is not trusted", kTrusts},
        Wrong{"true keeps\ntrusted changes\nchanges_only changes 1",
              "changes has no parameter 1", kTrusts},
        Wrong{"true keeps\ntrusted changes\nkeeps_only changes 1",
              "changes has no parameter 1", kTrusts},
        Wrong{"true g\ntrusted again\nchanges_only again 0",
              "parameter 0 of again is no address", kTrusts},
        Wrong{"true f\ntrusted changes", "no proof comes to changes", kTrusts},
        Wrong{"true f\nnever nothing", "no function nothing", kTrusts},
        Wrong{"true f\ntrusted odd\nstand_in nothing",
              "no proof comes to the stand-in nothing", kTrusts},
        Wrong{"true f\nassembly t", "no function bedrock_assembly_t", kTrusts},
        Wrong{"true f\nstand_in g", "no proof comes to the stand-in g",
              "declare void @g()\ndefine i1 @f() {\nentry:\n"
              "  call void @g()\n  ret i1 true\n}\n"},
        Wrong{"true f\ntrusted odd is_few", "is_few takes other than what odd",
              "define i64 @odd() {\nentry:\n  what\n}\n"
              "define i1 @is_few(i32 %n) {\nentry:\n  ret i1 true\n}\n"
              "define i1 @f() {\nentry:\n  %n = call i64 @odd()\n"
              "  ret i1 true\n}\n"},
        Wrong{"true f\ntrusted odd is_other", "no other for is_other",
              "define i64 @odd() {\nentry:\n  what\n}\n"
              "define i1 @is_other(i64 %n, i64 %other) {\nentry:\n"
              "  ret i1 true\n}\n"
              "define i1 @f() {\nentry:\n  %n = call i64 @odd()\n"
              "  ret i1 true\n}\n"},
        Wrong{"true f\ntrusted g small",
              "no unique for small at f/entry#1 > h/entry: it is no variable "
              "of the source in h",
              kNames},
        Wrong{"true of_two\ntrusted g small",
              "more than one unique for small at of_two/entry#1 > has/entry#1 "
              "> h/entry: in has, of_two",
              kNames},
        Wrong{"true of_either\ntrusted g small",
              "unique for small at of_either/entry#1 > has_another/entry may "
              "be each of unique.addr and unique1 in has_another",
              kNames},
        Wrong{"true of_either\ntrusted g small_of_either",
              "may be each of unique.addr and unique1 in has_another", kNames},
        Wrong{"true of_parameter\ntrusted g small_of_has",
              "no has__unique for small_of_has at of_parameter/entry", kNames},
        Wrong{"true of_result\ntrusted g small",
              "no unique for small at of_result/entry#1 > h/entry", kNames},
        Wrong{"true f\ntrusted g returned",
              "no retval for returned at f/entry#1 > h/entry", kNames},
        Wrong{"true f\ntrusted odd is_one", "is_one takes other than what odd",
              kTrusts},
        Wrong{"true f\ntrusted odd missing", "no predicate missing", kTrusts},
        Wrong{"true f\nends f is_other loop", "no other for is_other at f/loop",
              "define i64 @is_other(i64 %other) {\nentry:\n"
              "  ret i64 %other\n}\n"
              "define i1 @f(i1 %b) {\nentry:\n  br label %loop\nloop:\n"
              "  br i1 %b, label %loop, label %end\nend:\n  ret i1 true\n}\n"},
        Wrong{"true counts_all\nends count missing loop",
              "no predicate missing"},
        Wrong{"true counts_all\ncase count 0 1", "count is followed into"},
        Wrong{"true counts_all\nfrom_entry count",
              "`from_entry count` without a line `true count`"},
        Wrong{"true counts_all\ntrue not_past\nfrom_entry counts_all",
              "`from_entry` is of each claim"},
        Wrong{"true counts_all\nfrom_entry counts_all\nholds count below loop",
              "`from_entry` is of each claim"},
        Wrong{
            "true counts_all\nfrom_entry counts_all\nfollows count below loop",
            "`from_entry` is of each claim"},
        Wrong{"true counts_all\nfrom_entry counts_all\nends count below loop",
              "`from_entry` is of each claim"},
        Wrong{"true counts_all\nrequires count below",
              "count is followed into"}));

// What is taken for granted, as pairs of a kind and a function.
struct Paired {
  std::string_view name;
  std::string_view program;
  std::vector<std::string_view> pairs;
  std::string_view more = {};  // of the specification
  SpecWriter writer = SpecWriter::kAuthor;
};

// What the caller of `f` has to keep: that eight bytes at its parameter are of
// one object.
constexpr std::string_view kThere = "requires f there";

class PairedTest : public testing::TestWithParam<Paired> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PairedTest, IsOfItsKindAndFunction) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveText(absl::StrCat("declare void @takes(ptr)\n"
                             "declare i1 @bedrock_has_object(ptr, i64)\n"
                             "define i1 @there(ptr %p) {\nentry:\n"
                             "  %is = call i1 @bedrock_has_object(ptr %p, i64 "
                             "8)\n  ret i1 %is\n}\n",
                             kWholes, GetParam().program),
                absl::StrCat("true f\n", GetParam().more), GetParam().writer));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  EXPECT_THAT(report.pairs(), ElementsAreArray(GetParam().pairs));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Pairs, PairedTest,
    testing::Values(
        // That the program may end there is said beside the call.
        Paired{"EndsInACall",
               "declare void @_Z5abortv() #0\n"
               "define i1 @f() {\nentry:\n  call void @_Z5abortv()\n"
               "  unreachable\n}\nattributes #0 = { noreturn }\n",
               {"outside abort()", "stops abort()"}},
        Paired{"EndsInACallOfAPointer",
               "@stop = external global ptr\n"
               "define i1 @f() {\nentry:\n"
               "  %p = load ptr, ptr @stop, align 8\n"
               "  call void %p() #0\n  unreachable\n}\n"
               "attributes #0 = { noreturn }\n",
               {"alignment f", "pointer f", "stops a pointer"}},
        Paired{"AtomicLoad",
               "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
               "  store i32 1, ptr %v, align 4\n"
               "  %a = load atomic i32, ptr %v seq_cst, align 4\n"
               "  ret i1 true\n}\n",
               {"atomic f"}},
        Paired{"AtomicStore",
               "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
               "  store atomic i32 1, ptr %v seq_cst, align 4\n"
               "  ret i1 true\n}\n",
               {"atomic f"}},
        Paired{"AtomicAdd",
               "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
               "  store i32 1, ptr %v, align 4\n"
               "  %a = atomicrmw add ptr %v, i32 1 seq_cst, align 4\n"
               "  ret i1 true\n}\n",
               {"atomic f"}},
        Paired{"Exchange",
               "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
               "  store i32 1, ptr %v, align 4\n"
               "  %a = cmpxchg ptr %v, i32 1, i32 2 seq_cst seq_cst\n"
               "  ret i1 true\n}\n",
               {"atomic f"}},
        Paired{"Fence",
               "define i1 @f() {\nentry:\n  fence seq_cst\n  ret i1 true\n}\n",
               {"atomic f"}},
        // The innermost function is the one that assumes.
        Paired{"MemoryOfACaller",
               "define i32 @g(ptr %p) {\nentry:\n"
               "  %a = load i32, ptr %p, align 4\n  ret i32 %a\n}\n"
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %a = call i32 @g(ptr %p)\n  ret i1 true\n}\n",
               {"alignment g", "memory g"}},
        Paired{"PartsOfAValue",
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %a = load i128, ptr %p, align 16\n  ret i1 true\n}\n",
               {"alignment f", "memory f"}},
        Paired{"Promised",
               "define i1 @g(ptr align 4 %p) {\nentry:\n  ret i1 true\n}\n"
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %a = call i1 @g(ptr align 4 %p)\n  ret i1 true\n}\n",
               {"unset_or_null f"}},
        Paired{"Unset",
               "define i1 @f(i64 %n) {\nentry:\n"
               "  %x = alloca [4 x i32], align 4\n"
               "  store i32 1, ptr %x, align 4\n  %some = and i64 %n, 3\n"
               "  %p = getelementptr i32, ptr %x, i64 %some\n"
               "  %a = load i32, ptr %p, align 4\n"
               "  %c = icmp eq i32 %a, 0\n"
               "  br i1 %c, label %one, label %other\n"
               "one:\n  ret i1 true\nother:\n  ret i1 true\n}\n",
               {"unset_or_null f"}},
        Paired{"DeclaredOfACall",
               "define void @g() #0 {\nentry:\n  ret void\n}\n"
               "define i1 @f() {\nentry:\n  call void @g()\n  ret i1 true\n}\n"
               "attributes #0 = { memory(read) }\n",
               {"call f"}},
        Paired{"ThroughAPointer",
               "define i1 @f(ptr %g) {\nentry:\n  call void %g()\n"
               "  ret i1 true\n}\n",
               {"pointer f"}},
        // It is known which function that is, so the proof goes on in it.
        Paired{"ThroughAKnownPointer",
               "define i1 @g(i1 %a) {\nentry:\n  ret i1 %a\n}\n"
               "define i1 @f() {\nentry:\n  %v = alloca ptr, align 8\n"
               "  store ptr @g, ptr %v, align 8\n"
               "  %g = load ptr, ptr %v, align 8\n"
               "  %is = call i1 %g(i1 true)\n  ret i1 %is\n}\n",
               {}},
        // The same call of a function that takes or gives another type is
        // undefined. So are both more and fewer arguments.
        Paired{
            "ThroughAPointerOfAnotherParameter",
            "define void @g(i32 %a) {\nentry:\n  ret void\n}\n"
            "define i1 @f() {\nentry:\n  %g = select i1 true, ptr @g, ptr @g\n"
            "  call void %g(i8 1)\n  ret i1 true\n}\n",
            {"pointer f"}},
        Paired{
            "ThroughAPointerOfMoreParameters",
            "define void @g(i32 %a) {\nentry:\n  ret void\n}\n"
            "define i1 @f() {\nentry:\n  %g = select i1 true, ptr @g, ptr @g\n"
            "  call void %g()\n  ret i1 true\n}\n",
            {"pointer f"}},
        Paired{
            "ThroughAPointerOfAnotherResult",
            "define i8 @g() {\nentry:\n  ret i8 1\n}\n"
            "define i1 @f() {\nentry:\n  %g = select i1 true, ptr @g, ptr @g\n"
            "  %a = call i32 %g()\n  ret i1 true\n}\n",
            {"pointer f"}},
        Paired{
            "ThroughAPointerThatMayBeNull",
            "declare extern_weak void @g()\n"
            "define i1 @f() {\nentry:\n  %g = select i1 true, ptr @g, ptr @g\n"
            "  call void %g()\n  ret i1 true\n}\n",
            {"pointer f"}},
        Paired{
            "ThroughAPointerOfAGlobal",
            "@g = global i32 0\n"
            "define i1 @f() {\nentry:\n  %g = select i1 true, ptr @g, ptr @g\n"
            "  call void %g()\n  ret i1 true\n}\n",
            {"pointer f"}},
        // No proof goes into a function from itself.
        Paired{
            "ThroughAPointerToItself",
            "define void @g(i1 %more) {\nentry:\n"
            "  br i1 %more, label %again, label %end\nagain:\n"
            "  %g = select i1 true, ptr @g, ptr @g\n"
            "  call void %g(i1 false)\n  br label %end\nend:\n  ret void\n}\n"
            "define i1 @f(i1 %more) {\nentry:\n  call void @g(i1 %more)\n"
            "  ret i1 true\n}\n",
            {"pointer g"}},
        Paired{"Product",
               "define i1 @f(i64 %a, i64 %b) {\nentry:\n"
               "  %c = mul nsw i64 %a, %b\n  ret i1 true\n}\n",
               {"product f"}},
        Paired{"AnotherNumber",
               "define i1 @f(double %d) {\nentry:\n"
               "  %a = fptosi double %d to i32\n  ret i1 true\n}\n",
               {"other f"}},
        // Of a claim nobody checks it, where a call is checked for it.
        Paired{"CasesOfAClaim",
               "define i1 @f(i32 %n) {\nentry:\n"
               "  %is = icmp eq i32 %n, 1\n  ret i1 %is\n}\n",
               {"case f"},
               "case f 0 1"},
        // What is at %p is taken to be no such member.
        Paired{"AMemberKeptApart",
               "%struct.a = type { i32 }\n"
               "define i1 @f(ptr %s, ptr %p) {\nentry:\n"
               "  %m = getelementptr %struct.a, ptr %s, i32 0, i32 0\n"
               "  store i32 1, ptr %m, align 1\n"
               "  store i32 2, ptr %p, align 1\n"
               "  %n = load i32, ptr %m, align 1\n"
               "  %is = icmp eq i32 %n, 1\n  ret i1 %is\n}\n",
               {"alignment f", "field struct.a member 0", "memory f"},
               "field struct.a 0"},
        // It calls one of them, and they are said of the members alone.
        Paired{"AnAllocatorAndAReleaser",
               "%struct.a = type { ptr, ptr }\n"
               "define i1 @f(ptr %s) {\nentry:\n"
               "  %m = getelementptr %struct.a, ptr %s, i32 0, i32 0\n"
               "  %g = load ptr, ptr %m, align 1\n"
               "  %p = call ptr %g(i64 4)\n"
               "  %none = icmp eq ptr %p, null\n"
               "  br i1 %none, label %end, label %read\nread:\n"
               "  %b = load i8, ptr %p, align 1\n"
               "  %is = icmp eq i8 %b, 0\n  ret i1 %is\n"
               "end:\n  ret i1 true\n}\n",
               {"allocator struct.a member 0", "memory f", "pointer f",
                "releaser struct.a member 1"},
               "allocator struct.a 0 0\nreleaser struct.a 1"},
        // A C++ name, as a specification may write it.
        Paired{"NameOfCpp",
               "define i32 @_ZNSt3__13getB3tagEPi(ptr %p) {\nentry:\n"
               "  %a = load i32, ptr %p, align 4\n  ret i32 %a\n}\n"
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %a = call i32 @_ZNSt3__13getB3tagEPi(ptr %p)\n"
               "  ret i1 true\n}\n",
               {"alignment std::get(int*)", "memory std::get(int*)"}},
        Paired{"Trusted",
               "define void @g(ptr %p) {\nentry:\n  ret void\n}\n"
               "define i1 @f() {\nentry:\n  %v = alloca i32\n"
               "  call void @g(ptr %v)\n  ret i1 true\n}\n",
               {"changes_nothing g", "keeps_none g", "trusted g"},
               "trusted g\nkeeps_none g\nchanges_nothing g"},
        // Its last byte is the object's last one.
        Paired{"InAnObject",
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %q = getelementptr i8, ptr %p, i64 4\n"
               "  %a = load i32, ptr %q, align 1\n  ret i1 true\n}\n",
               {kThere},
               kThere},
        Paired{"PastAnObject",
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %q = getelementptr i8, ptr %p, i64 5\n"
               "  %a = load i32, ptr %q, align 1\n  ret i1 true\n}\n",
               {"memory f", kThere},
               kThere},
        Paired{"BeforeAnObject",
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %q = getelementptr i8, ptr %p, i64 -1\n"
               "  %a = load i32, ptr %q, align 1\n  ret i1 true\n}\n",
               {"memory f", kThere},
               kThere},
        Paired{"InAnObjectAtSomeMultiple",
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %a = load i32, ptr %p, align 4\n  ret i1 true\n}\n",
               {"alignment f", kThere},
               kThere},
        // It may have freed the object, whether or not it was given it.
        Paired{"ACallOutsideMayEndAnObject",
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %v = alloca i32, align 4\n  call void @takes(ptr %v)\n"
               "  %a = load i32, ptr %p, align 1\n  ret i1 true\n}\n",
               {"memory f", "outside takes", kThere},
               kThere},
        Paired{"ACallOutsideThatFreesNone",
               "define i1 @f(ptr %p) {\nentry:\n  call void @takes(ptr null)\n"
               "  %a = load i32, ptr %p, align 1\n  ret i1 true\n}\n",
               {"frees_none takes", kThere, "trusted takes"},
               "requires f there\ntrusted takes\nfrees_none takes"},
        Paired{"InOneOfTwoObjects",
               "define i1 @f(ptr %p, i1 %b) {\nentry:\n"
               "  %q = getelementptr i8, ptr %p, i64 4\n"
               "  %r = select i1 %b, ptr %p, ptr %q\n"
               "  %a = load i32, ptr %r, align 1\n  ret i1 true\n}\n",
               {kThere},
               kThere},
        Paired{"AnObjectIsThereAfterALoop",
               "define i1 @f(ptr %p, i32 %n) {\nentry:\n"
               "  br label %loop\nloop:\n"
               "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
               "  %more = icmp ult i32 %i, %n\n"
               "  br i1 %more, label %turn, label %end\nturn:\n"
               "  %a = load i32, ptr %p, align 1\n"
               "  %next = add i32 %i, 1\n  br label %loop\nend:\n"
               "  %b = load i32, ptr %p, align 1\n  ret i1 true\n}\n",
               {kThere},
               kThere},
        Paired{"ALoopMayEndAnObject",
               "define i1 @f(ptr %p, i32 %n) {\nentry:\n"
               "  br label %loop\nloop:\n"
               "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
               "  %more = icmp ult i32 %i, %n\n"
               "  br i1 %more, label %turn, label %end\nturn:\n"
               "  call void @takes(ptr null)\n"
               "  %next = add i32 %i, 1\n  br label %loop\nend:\n"
               "  %b = load i32, ptr %p, align 1\n  ret i1 true\n}\n",
               {"memory f", "outside takes", kThere},
               kThere},
        Paired{"TypeOfAParameter",
               "define i1 @f(ptr align 4 dereferenceable(8) %p) {\nentry:\n"
               "  %q = getelementptr i8, ptr %p, i64 4\n"
               "  %a = load i32, ptr %q, align 4\n  ret i1 true\n}\n",
               {"given f"}},
        Paired{"PastTheTypeOfAParameter",
               "define i1 @f(ptr dereferenceable(8) %p) {\nentry:\n"
               "  %q = getelementptr i8, ptr %p, i64 6\n"
               "  %a = load i32, ptr %q, align 1\n  ret i1 true\n}\n",
               {"given f", "memory f"}},
        Paired{"AtSomePlaceInAnObject",
               "define i1 @f(ptr %p, i64 %n) {\nentry:\n"
               "  %i = and i64 %n, 7\n"
               "  %q = getelementptr i8, ptr %p, i64 %i\n"
               "  %a = load i32, ptr %q, align 1\n  ret i1 true\n}\n",
               {"memory f", kThere},
               kThere},
        // An empty text has an end, wherever it is.
        Paired{"NoBytesAfterAnAddress",
               "define i1 @f(ptr %p, i64 %n) {\nentry:\n"
               "  %none = icmp eq i64 %n, 0\n"
               "  br i1 %none, label %end, label %some\nend:\n"
               "  %q = getelementptr inbounds i8, ptr %p, i64 %n\n"
               "  %same = icmp eq ptr %p, %q\n  ret i1 %same\nsome:\n"
               "  ret i1 true\n}\n",
               {}},
        Paired{"NoBytesOrThoseOfAnObject",
               "define i1 @f(ptr %p, i64 %n) {\nentry:\n"
               "  %none = icmp eq i64 %n, 0\n"
               "  %is = call i1 @bedrock_has_object(ptr %p, i64 %n)\n"
               "  %either = or i1 %none, %is\n"
               "  br i1 %either, label %end, label %other\nend:\n"
               "  %q = getelementptr inbounds i8, ptr %p, i64 %n\n"
               "  %more = icmp uge ptr %q, null\n  ret i1 %more\nother:\n"
               "  ret i1 true\n}\n",
               {}},
        Paired{"SomeBytesAfterAnAddress",
               "define i1 @f(ptr %p, i64 %n) {\nentry:\n"
               "  %few = icmp ule i64 %n, 1\n"
               "  br i1 %few, label %end, label %some\nend:\n"
               "  %q = getelementptr inbounds i8, ptr %p, i64 %n\n"
               "  %more = icmp uge ptr %q, null\n  ret i1 %more\nsome:\n"
               "  ret i1 true\n}\n",
               {"memory f"}},
        Paired{"AwayFromAnAddressAndBack",
               "define i1 @f(ptr %p, i64 %n) {\nentry:\n"
               "  %one = icmp eq i64 %n, 1\n"
               "  br i1 %one, label %back, label %end\nback:\n"
               "  %q = getelementptr inbounds [1 x i8], ptr %p, i64 %n, i64 "
               "-1\n"
               "  %same = icmp eq ptr %p, %q\n  ret i1 %same\nend:\n"
               "  ret i1 true\n}\n",
               {"memory f"}},
        // The code of a claim may ask, as the guarantee of a function does.
        Paired{"AnObjectIsAskedFor",
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %is = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
               "  br i1 %is, label %yes, label %no\nyes:\n"
               "  %q = getelementptr i8, ptr %p, i64 4\n"
               "  %a = load i32, ptr %q, align 1\n  ret i1 true\nno:\n"
               "  ret i1 true\n}\n",
               {}},
        Paired{"NoObjectIsAskedFor",
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %is = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
               "  br i1 %is, label %yes, label %no\nyes:\n  ret i1 true\nno:\n"
               "  %a = load i32, ptr %p, align 1\n  ret i1 true\n}\n",
               {"memory f"}},
        // What it says after the call is so until the next one.
        Paired{"AnObjectIsAskedForAfterACallOutside",
               "define i1 @f(ptr %p) {\nentry:\n  call void @takes(ptr null)\n"
               "  %is = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
               "  br i1 %is, label %yes, label %no\nyes:\n"
               "  %a = load i32, ptr %p, align 1\n  ret i1 true\nno:\n"
               "  ret i1 true\n}\n",
               {"outside takes"}},
        Paired{"AnEndedVariableIsNoObject",
               "define ptr @g() {\nentry:\n  %v = alloca i32, align 4\n"
               "  ret ptr %v\n}\n"
               "define i1 @f() {\nentry:\n  %q = call ptr @g()\n"
               "  %is = call i1 @bedrock_has_object(ptr %q, i64 4)\n"
               "  %no = xor i1 %is, true\n  ret i1 %no\n}\n",
               {}},
        Paired{"AnEndedVariableIsNoObjectAfterALoop",
               "define ptr @g() {\nentry:\n  %v = alloca i32, align 4\n"
               "  ret ptr %v\n}\n"
               "define i1 @f(i32 %n) {\nentry:\n  %q = call ptr @g()\n"
               "  br label %loop\nloop:\n"
               "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
               "  %more = icmp ult i32 %i, %n\n"
               "  br i1 %more, label %turn, label %after\nturn:\n"
               "  %next = add i32 %i, 1\n  br label %loop\nafter:\n"
               "  %is = call i1 @bedrock_has_object(ptr %q, i64 4)\n"
               "  %no = xor i1 %is, true\n  ret i1 %no\n}\n",
               {}},
        // What was no object before the call may be one after it, and is no
        // longer for that.
        Paired{"NoObjectBeforeACallOutside",
               "@kept = global ptr null\n"
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %is = call i1 @bedrock_has_object(ptr %p, i64 8)\n"
               "  br i1 %is, label %end, label %no\nno:\n"
               "  call void @takes(ptr null)\n"
               "  %q = load ptr, ptr @kept, align 1\n"
               "  %same = icmp eq ptr %q, %p\n"
               "  br i1 %same, label %read, label %end\nread:\n"
               "  %r = getelementptr i8, ptr %q, i64 8\n"
               "  %a = load i32, ptr %r, align 1\n  ret i1 true\nend:\n"
               "  ret i1 true\n}\n",
               {"memory f", "outside takes"}},
        Paired{"AnObjectIsGivenOn",
               "define void @g(ptr %p) {\nentry:\n  ret void\n}\n"
               "define i1 @f(ptr %p) {\nentry:\n  call void @g(ptr %p)\n"
               "  ret i1 true\n}\n",
               {kThere, "trusted g"},
               "requires f there\ntrusted g\nrequires g there"},
        // Nothing but the way says that it is in `%v`, or in what was `%v`.
        Paired{"IsAVariableOnThisWay",
               "@kept = global ptr null\n"
               "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
               "  call void @takes(ptr %v)\n"
               "  %q = load ptr, ptr @kept, align 1\n"
               "  %is = icmp eq ptr %q, %v\n"
               "  br i1 %is, label %yes, label %no\nyes:\n"
               "  %a = load i32, ptr %q, align 1\n  ret i1 true\nno:\n"
               "  ret i1 true\n}\n",
               {"outside takes"}},
        Paired{"IsPastAVariableOnThisWay",
               "@kept = global ptr null\n"
               "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
               "  call void @takes(ptr %v)\n"
               "  %q = load ptr, ptr @kept, align 1\n"
               "  %is = icmp eq ptr %q, %v\n"
               "  br i1 %is, label %yes, label %no\nyes:\n"
               "  %a = load i64, ptr %q, align 1\n  ret i1 true\nno:\n"
               "  ret i1 true\n}\n",
               {"memory f", "outside takes"}},
        Paired{"WasAVariableOnThisWay",
               "@kept = global ptr null\n@other = global i32 0, align 4\n"
               "define ptr @g() {\nentry:\n  %v = alloca i32, align 4\n"
               "  call void @takes(ptr %v)\n"
               "  %q = load ptr, ptr @kept, align 1\n"
               "  %is = icmp eq ptr %q, %v\n"
               "  br i1 %is, label %yes, label %no\nyes:\n"
               "  ret ptr %q\nno:\n  ret ptr @other\n}\n"
               "define i1 @f() {\nentry:\n  %q = call ptr @g()\n"
               "  %a = load i32, ptr %q, align 1\n  ret i1 true\n}\n",
               {"memory f", "outside takes"}},
        Paired{"PartsOfAVariable",
               "define i1 @f() {\nentry:\n  %v = alloca i128, align 16\n"
               "  store i128 1, ptr %v, align 16\n"
               "  %a = load i128, ptr %v, align 16\n  ret i1 true\n}\n",
               {}},
        Paired{"InAGlobal",
               "@global = global [2 x i32] zeroinitializer, align 4\n"
               "define i1 @f(i64 %n) {\nentry:\n  %i = and i64 %n, 1\n"
               "  %q = getelementptr i32, ptr @global, i64 %i\n"
               "  %a = load i32, ptr %q, align 1\n  ret i1 true\n}\n",
               {}},
        Paired{"PastAGlobal",
               "@global = global [2 x i32] zeroinitializer, align 4\n"
               "define i1 @f(i64 %n) {\nentry:\n  %i = and i64 %n, 3\n"
               "  %q = getelementptr i32, ptr @global, i64 %i\n"
               "  %a = load i32, ptr %q, align 1\n  ret i1 true\n}\n",
               {"memory f"}},
        // What is at an address of a global is of that global alone, whatever
        // else is known of the address. So the use is not proven.
        Paired{"PastAGlobalIntoAnObject",
               "@global = global i32 0, align 4\n"
               "define i1 @f(ptr %p, i64 %n) {\nentry:\n"
               "  %q = getelementptr i8, ptr @global, i64 %n\n"
               "  %c = icmp eq ptr %p, %q\n"
               "  br i1 %c, label %same, label %other\n"
               "same:\n  %a = load i32, ptr %q, align 1\n  ret i1 true\n"
               "other:\n  ret i1 true\n}\n",
               {"memory f", kThere},
               kThere},
        // What the type says of a number that is not ours is given, as of a
        // bool.
        Paired{"ANumberOfARangeThatIsGiven",
               "define i1 @f(ptr %p) {\n"
               "entry:\n"
               "  %a = load i8, ptr %p, align 1, !range !0\n"
               "  %c = icmp ult i8 %a, 2\n"
               "  ret i1 %c\n"
               "}\n"
               "!0 = !{i8 0, i8 2}\n",
               {"range f", kThere},
               kThere},
        // Of what the program stores, only what was there before is given.
        Paired{"AStoreOfAnotherNumber",
               "define i1 @f(ptr dereferenceable(8) %p, ptr dereferenceable(8) "
               "%q) {\n"
               "entry:\n"
               "  %same = icmp eq ptr %p, %q\n"
               "  br i1 %same, label %one, label %two\n"
               "one:\n"
               "  ret i1 true\n"
               "two:\n"
               "  store i8 2, ptr %q, align 1\n"
               "  %a = load i8, ptr %p, align 1, !range !0\n"
               "  %c = icmp ult i8 %a, 2\n"
               "  ret i1 %c\n"
               "}\n"
               "!0 = !{i8 0, i8 2}\n",
               {"given f", "range f"}},
        Paired{"AStoreOfANumberInTheRange",
               "define i1 @f(ptr dereferenceable(8) %p, ptr dereferenceable(8) "
               "%q) {\n"
               "entry:\n"
               "  store i8 1, ptr %q, align 1\n"
               "  %a = load i8, ptr %p, align 1, !range !0\n"
               "  %c = icmp ult i8 %a, 2\n"
               "  ret i1 %c\n"
               "}\n"
               "!0 = !{i8 0, i8 2}\n",
               {"given f", "range f"}},
        Paired{"AGivenNumberThatIsInItsRange",
               "define i1 @is_one(ptr %p) {\n"
               "entry:\n"
               "  %a = load i8, ptr %p, align 1\n"
               "  %c = icmp eq i8 %a, 1\n"
               "  ret i1 %c\n"
               "}\n"
               "define i1 @f(ptr dereferenceable(8) %p) {\n"
               "entry:\n"
               "  %a = load i8, ptr %p, align 1, !range !0\n"
               "  ret i1 true\n"
               "}\n"
               "!0 = !{i8 0, i8 2}\n",
               {"given f", "requires f is_one"},
               "requires f is_one"},
        Paired{"ANumberThatIsInItsRange",
               "define i1 @f() {\n"
               "entry:\n"
               "  %v = alloca i8, align 1\n"
               "  store i8 1, ptr %v, align 1\n"
               "  %a = load i8, ptr %v, align 1, !range !0\n"
               "  ret i1 true\n"
               "}\n"
               "!0 = !{i8 0, i8 2}\n",
               {}},
        // Two objects are one or have no byte in common. Of another size, they
        // are not one.
        Paired{"TwoObjects",
               "define i1 @f(ptr %p, ptr %q) {\nentry:\n"
               "  store i64 1, ptr %p, align 1\n"
               "  %r = getelementptr i8, ptr %q, i64 8\n"
               "  store i64 2, ptr %r, align 1\n"
               "  %a = load i64, ptr %p, align 1\n"
               "  %c = icmp eq i64 %a, 1\n  ret i1 %c\n}\n",
               {"requires f wholes"},
               "requires f wholes"},
        Paired{"TwoObjectsAtTwoAddresses",
               "define i1 @f(ptr %p, ptr %q) {\nentry:\n"
               "  %same = icmp eq ptr %p, %q\n"
               "  br i1 %same, label %one, label %two\n"
               "one:\n  ret i1 true\n"
               "two:\n  store i64 1, ptr %p, align 1\n"
               "  store i64 2, ptr %q, align 1\n"
               "  %a = load i64, ptr %p, align 1\n"
               "  %c = icmp eq i64 %a, 1\n  ret i1 %c\n}\n",
               {"requires f alike"},
               "requires f alike"},
        // The global is used before and after the object is known.
        Paired{"AnObjectAndTwoGlobals",
               "@one = global i32 0, align 4\n@two = global i32 0, align 4\n"
               "define i1 @f(ptr %p) {\nentry:\n"
               "  store i32 1, ptr @one, align 1\n"
               "  store i32 1, ptr @two, align 1\n"
               "  store i64 2, ptr %p, align 1\n"
               "  %a = load i32, ptr @one, align 1\n"
               "  %b = load i32, ptr @two, align 1\n"
               "  %c = icmp eq i32 %a, %b\n  ret i1 %c\n}\n",
               {"requires f whole"},
               "requires f whole"},
        Paired{"AnObjectIfAnyAndAGlobal",
               "@one = global i32 0, align 4\n"
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %none = icmp eq ptr %p, null\n"
               "  br i1 %none, label %no, label %yes\n"
               "no:\n  ret i1 true\n"
               "yes:\n  store i32 1, ptr @one, align 1\n"
               "  store i64 2, ptr %p, align 1\n"
               "  %a = load i32, ptr @one, align 1\n"
               "  %c = icmp eq i32 %a, 1\n  ret i1 %c\n}\n",
               {"requires f whole_if_any"},
               "requires f whole_if_any"},
        // A call may end the object of the caller, but no variable and no
        // global.
        Paired{"WholeObjectsThatAreGiven",
               "@one = global i64 0, align 8\n"
               "define i1 @f(ptr %p) {\nentry:\n"
               "  %v = alloca i64, align 8\n"
               "  call void @asks(ptr %p)\n"
               "  call void @asks(ptr %v)\n  call void @asks(ptr @one)\n"
               "  ret i1 true\n}\n",
               {"requires f whole", "trusted asks"},
               "requires f whole\ntrusted asks\nrequires asks whole"},
        Paired{"TwoGlobals",
               "@one = global i32 0, align 4\n@two = global i32 0, align 4\n"
               "define i1 @f() {\nentry:\n"
               "  store i32 1, ptr @one, align 1\n"
               "  store i32 2, ptr @two, align 1\n"
               "  %a = load i32, ptr @one, align 1\n"
               "  %c = icmp eq i32 %a, 1\n  ret i1 %c\n}\n",
               {}},
        // The number may be anything that the call left, so the use of the
        // global is not proven. But if it is one, it is not one of the
        // variable.
        Paired{"AVariableAndSomePlaceInAGlobal",
               "@global = global [2 x i32] zeroinitializer, align 4\n"
               "@n = global i64 0, align 8\n"
               "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
               "  call void @takes(ptr %v)\n"
               "  store i32 1, ptr %v, align 4\n"
               "  %n = load i64, ptr @n, align 1\n"
               "  %g = ptrtoint ptr @global to i64\n"
               "  %at = add i64 %g, %n\n  %q = inttoptr i64 %at to ptr\n"
               "  store i32 2, ptr %q, align 1\n"
               "  %a = load i32, ptr %v, align 4\n"
               "  %c = icmp eq i32 %a, 1\n  ret i1 %c\n}\n",
               {"memory f", "outside takes"}},
        // It may do what is undefined, or leave something unset.
        Paired{"CallOutside",
               "define i1 @f() {\nentry:\n"
               "  call void @takes(ptr null)\n  ret i1 true\n}\n",
               {"outside takes"}},
        // No caller of `f` is proven to keep it.
        Paired{"WhatACallerOwes",
               "define i1 @few(i64 %a) {\nentry:\n"
               "  %few = icmp ult i64 %a, 4\n  ret i1 %few\n}\n"
               "define i1 @f(i64 %a) {\nentry:\n  ret i1 true\n}\n",
               {"requires f few"},
               "requires f few"},
        // A copy to a part of what it is of is undefined.
        Paired{"CopyOfWhatMayOverlap",
               "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
               "define i1 @f(ptr dereferenceable(4) %p, "
               "ptr dereferenceable(4) %q) {\nentry:\n"
               "  call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %q, i64 4, "
               "i1 false)\n  ret i1 true\n}\n",
               {"given f", "memory f"}},
        Paired{"CopyOfWhatIsApart",
               "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
               "define i1 @f(ptr dereferenceable(8) %p) {\nentry:\n"
               "  %q = getelementptr i8, ptr %p, i64 4\n"
               "  call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %q, i64 4, "
               "i1 false)\n  ret i1 true\n}\n",
               {"given f"}},
        // What is returned in memory: nobody else has a way to it.
        Paired{"ReturnedStruct",
               "%struct.s = type { i32, i32 }\n"
               "define void @g(ptr dead_on_unwind noalias writable "
               "sret(%struct.s) align 4 %r) {\nentry:\n  ret void\n}\n"
               "define i1 @f() {\nentry:\n  %v = alloca %struct.s, align 4\n"
               "  call void @g(ptr dead_on_unwind writable "
               "sret(%struct.s) align 4 %v)\n  ret i1 true\n}\n",
               {}},
        Paired{"ReturnedStructWithAnotherWay",
               "%struct.s = type { i32, i32 }\n"
               "define void @g(ptr noalias sret(%struct.s) align 4 %r, "
               "ptr %p) {\nentry:\n  ret void\n}\n"
               "define i1 @f() {\nentry:\n  %v = alloca %struct.s, align 4\n"
               "  call void @g(ptr sret(%struct.s) align 4 %v, ptr %v)\n"
               "  ret i1 true\n}\n",
               {"unset_or_null f"}},
        Paired{"ReturnedStructWhoseAddressIsKept",
               "%struct.s = type { i32, i32 }\n"
               "define void @g(ptr noalias sret(%struct.s) align 4 %r) "
               "{\nentry:\n  ret void\n}\n"
               "define i1 @f() {\nentry:\n  %v = alloca %struct.s, align 4\n"
               "  call void @takes(ptr %v)\n"
               "  call void @g(ptr sret(%struct.s) align 4 %v)\n"
               "  ret i1 true\n}\n",
               {"outside takes", "unset_or_null f"}},
        // `%other` is no way to `%v`.
        Paired{"ReturnedStructAndAnother",
               "%struct.s = type { i32, i32 }\n"
               "define void @g(ptr noalias sret(%struct.s) align 4 %r, "
               "ptr %p) {\nentry:\n  ret void\n}\n"
               "define i1 @f() {\nentry:\n  %v = alloca %struct.s, align 4\n"
               "  %other = alloca i32, align 4\n"
               "  call void @g(ptr sret(%struct.s) align 4 %v, ptr %other)\n"
               "  ret i1 true\n}\n",
               {}},
        // What the memory holds may be an address of it.
        Paired{"ReturnedStructAndAnyNumber",
               "%struct.s = type { i32, i32 }\n"
               "define void @g(ptr noalias sret(%struct.s) align 4 %r) "
               "{\nentry:\n  ret void\n}\n"
               "define i1 @f(double %a) {\nentry:\n"
               "  %v = alloca %struct.s, align 4\n"
               "  %w = alloca double, align 8\n"
               "  %b = fmul double %a, %a\n  store double %b, ptr %w, align 8\n"
               "  call void @g(ptr sret(%struct.s) align 4 %w)\n"
               "  call void @g(ptr sret(%struct.s) align 4 %v)\n"
               "  ret i1 true\n}\n",
               {"unset_or_null f"}},
        Paired{"ReturnedStructAndAnyNumberAfterALoop",
               "%struct.s = type { i32, i32 }\n"
               "define void @g(ptr noalias sret(%struct.s) align 4 %r) "
               "{\nentry:\n  ret void\n}\n"
               "define i1 @f(double %a, i32 %n) {\nentry:\n"
               "  %v = alloca %struct.s, align 4\n"
               "  %w = alloca double, align 8\n"
               "  call void @g(ptr sret(%struct.s) align 4 %v)\n"
               "  call void @g(ptr sret(%struct.s) align 4 %w)\n"
               "  %b = fmul double %a, %a\n  store double %b, ptr %w, align 8\n"
               "  br label %loop\nloop:\n"
               "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
               "  %more = icmp ult i32 %i, %n\n"
               "  br i1 %more, label %turn, label %end\nturn:\n"
               "  store double %b, ptr %w, align 8\n"
               "  %next = add i32 %i, 1\n  br label %loop\nend:\n"
               "  call void @g(ptr sret(%struct.s) align 4 %v)\n"
               "  ret i1 true\n}\n",
               {"unset_or_null f"}},
        // Of a caller's memory nothing is known, nor of a type without a name.
        Paired{"StructOfACaller",
               "define void @g(ptr noalias writable dead_on_return(4) %r) "
               "{\nentry:\n  ret void\n}\n"
               "define i1 @f(ptr %p) {\nentry:\n  call void @g(ptr %p)\n"
               "  ret i1 true\n}\n",
               {"unset_or_null f"}},
        Paired{"ReturnedArray",
               "define void @g(ptr sret([2 x i32]) %r) {\nentry:\n"
               "  ret void\n}\n"
               "define i1 @f() {\nentry:\n  %v = alloca [2 x i32], align 4\n"
               "  call void @g(ptr sret([2 x i32]) %v)\n  ret i1 true\n}\n",
               {"unset_or_null f"}},
        Paired{"ReturnedStructOfUnknownSize",
               "%struct.s = type opaque\n"
               "define void @g(ptr sret(%struct.s) %r) {\nentry:\n"
               "  ret void\n}\n"
               "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
               "  call void @g(ptr sret(%struct.s) %v)\n  ret i1 true\n}\n",
               {"unset_or_null f"}},
        Paired{"CopyOfAVariable",
               "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
               "define void @g(ptr dereferenceable(4) %p) #0 {\nentry:\n"
               "  %v = alloca i32, align 4\n  store i32 1, ptr %v, align 4\n"
               "  call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %v, i64 4, "
               "i1 false)\n  ret void\n}\n"
               "define i1 @f(ptr dereferenceable(4) %p) {\nentry:\n"
               "  call void @g(ptr %p)\n  ret i1 true\n}\n"
               "attributes #0 = { memory(none) }\n",
               {"call g", "given f"}},
        // `%q` may be the address of `%v`.
        Paired{"CopyToAVariable",
               "@kept = global ptr null\n"
               "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
               "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
               "  call void @takes(ptr %v)\n"
               "  %q = load ptr, ptr @kept, align 1\n"
               "  call void @llvm.memcpy.p0.p0.i64(ptr %v, ptr %q, i64 4, "
               "i1 false)\n  ret i1 true\n}\n",
               {"memory f", "outside takes"}},
        // These are seen to on the way through the function.
        Paired{"DeclaredToUseNoMemory",
               "define i64 @g(i64 %a) #0 {\nentry:\n"
               "  %v = alloca i64, align 8\n  store i64 %a, ptr %v, align 8\n"
               "  %b = load i64, ptr %v, align 8\n  ret i64 %b\n}\n"
               "define i1 @f(i64 %n) {\nentry:\n"
               "  %a = call i64 @g(i64 %n)\n  ret i1 true\n}\n"
               "attributes #0 = { memory(none) willreturn }\n",
               {}},
        Paired{"UsesMemoryAllTheSame",
               "define void @g(ptr %p) #0 {\nentry:\n"
               "  store i32 1, ptr %p, align 4\n  ret void\n}\n"
               "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
               "  call void @g(ptr %v)\n  ret i1 true\n}\n"
               "attributes #0 = { memory(none) }\n",
               {"call g"}},
        Paired{"CopiesMemoryAllTheSame",
               "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n"
               "define void @g(ptr %p) #0 {\nentry:\n"
               "  %v = alloca i32, align 4\n"
               "  call void @llvm.memcpy.p0.p0.i64(ptr %v, ptr %p, i64 4, "
               "i1 false)\n  ret void\n}\n"
               "define i1 @f() {\nentry:\n  %v = alloca i32, align 4\n"
               "  store i32 1, ptr %v, align 4\n"
               "  call void @g(ptr %v)\n  ret i1 true\n}\n"
               "attributes #0 = { memory(none) }\n",
               {"call g"}},
        Paired{"MayNotReturnAllTheSame",
               "define void @g(i32 %n) #0 {\nentry:\n"
               "  br label %loop\nloop:\n"
               "  %i = phi i32 [ 0, %entry ], [ %next, %turn ]\n"
               "  %more = icmp ult i32 %i, %n\n"
               "  br i1 %more, label %turn, label %end\nturn:\n"
               "  %next = add i32 %i, 1\n  br label %loop\nend:\n"
               "  ret void\n}\n"
               "define i1 @f(i32 %n) {\nentry:\n"
               "  call void @g(i32 %n)\n  ret i1 true\n}\n"
               "attributes #0 = { willreturn }\n",
               {"call g"}},
        Paired{"CallsOutsideAllTheSame",
               "define void @g() #0 {\nentry:\n"
               "  call void @takes(ptr null)\n  ret void\n}\n"
               "define i1 @f() {\nentry:\n"
               "  call void @g()\n  ret i1 true\n}\n"
               "attributes #0 = { willreturn }\n",
               {"call g", "outside takes"}},
        Paired{"ProductOfASmallNumber",
               "define i1 @f(i64 %n) {\nentry:\n  %a = and i64 %n, 255\n"
               "  %b = mul nsw i64 8, %a\n  ret i1 true\n}\n",
               {}},
        Paired{"ProductWithANegativeNumber",
               "define i1 @f(i64 %n) {\nentry:\n  %a = and i64 %n, 255\n"
               "  %b = mul nsw i64 %a, -8\n  ret i1 true\n}\n",
               {"product f"}},
        Paired{"ProductOf48Bits",
               "define i1 @f(i48 %n) {\nentry:\n  %a = and i48 %n, 255\n"
               "  %b = mul nsw i48 %a, 8\n  ret i1 true\n}\n",
               {"product f"}},
        Paired{"ProductOfAnyNumber",
               "define i1 @f(i64 %n) {\nentry:\n"
               "  %b = mul nsw i64 %n, 8\n  ret i1 true\n}\n",
               {"product f"}},
        Paired{"WhetherANumberIsConstant",
               "declare i1 @llvm.is.constant.i64(i64) #0\n"
               "define i1 @f() {\nentry:\n  %v = alloca i64, align 8\n"
               "  %n = load i64, ptr %v, align 8\n"
               "  %b = call i1 @llvm.is.constant.i64(i64 %n)\n"
               "  ret i1 true\n}\n"
               "attributes #0 = { memory(none) }\n",
               {}},
        Paired{"StandIn",
               "define void @g() {\nentry:\n  ret void\n}\n"
               "define i1 @f() {\nentry:\n"
               "  call void @g()\n  ret i1 true\n}\n",
               {"stand_in g"},
               "stand_in g"},
        Paired{"ProvenStandIn",
               "define void @g() {\nentry:\n  ret void\n}\n"
               "define i1 @f() {\nentry:\n"
               "  call void @g()\n  ret i1 true\n}\n",
               {"rests_on h"},
               "stand_in g of h",
               SpecWriter::kGuarantees},
        Paired{"LimitsOfAMember",
               "%struct.s = type { i32 }\n"
               "define i1 @f(ptr %p) {\nentry:\n  ret i1 true\n}\n",
               {"field struct.s member 0"},
               "field struct.s 0 range 0 5"}),
    [](const auto &each) { return std::string(each.param.name); });

}  // namespace
}  // namespace bedrock
