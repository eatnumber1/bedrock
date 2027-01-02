// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whole programs in LLVM's language that clang makes of no two versions of one
// C program: what a call and an end have to be the same in, and what of a
// specification cannot be.
//
// No proof was tried, for the reasons in equivalence_test.cc.
#include "bedrock/equivalence/check.h"

// include-cleaner looks for pthread_attr_t here, not in <pthread.h>.
#include <bits/pthreadtypes.h>
#include <pthread.h>

#include <cstddef>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_replace.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/status.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::AllOf;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::EndsWith;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;

constexpr std::string_view kDeclared = R"(
%struct.a = type { i32, i32 }
@variable = global i32 0
declare i32 @outside(i32, i32)
declare i32 @another(i32, i32)
)";

// Answers `left` questions and no more.
class FailingSolver : public Solver {
 public:
  explicit FailingSolver(int left) : Solver(Z3_PATH), left_(left) {}
  absl::StatusOr<Answer> Ask(const std::string &question,
                             Effort effort) override {
    if (left_-- <= 0) return InternalErrorBuilder() << "no solver";
    return Solver::Ask(question, effort);
  }

 private:
  int left_;
};

absl::StatusOr<Report> CompareTexts(std::string_view before,
                                    std::string_view now,
                                    std::string_view spec_text,
                                    std::optional<int> left = std::nullopt) {
  ASSIGN_OR_RETURN(Module old_module,
                   ParseModule(absl::StrCat(kDeclared, before)));
  ASSIGN_OR_RETURN(Module new_module,
                   ParseModule(absl::StrCat(kDeclared, now)));
  ASSIGN_OR_RETURN(Spec spec, ParseSpec(spec_text));
  if (left.has_value()) {
    FailingSolver failing(*left);
    return Compare(old_module, new_module, spec, failing, {.threads = 1});
  }
  Solver solver(Z3_PATH);
  return Compare(old_module, new_module, spec, solver, {});
}

// No proof goes on, or says anything, without an answer.
void EndsWhereverTheSolverFails(std::string_view before, std::string_view now,
                                std::string_view spec) {
  absl::Status status = absl::InternalError("not run");
  for (int left = 0; !status.ok(); ++left) {
    status = CompareTexts(before, now, spec, left).status();
    if (!status.ok()) EXPECT_THAT(absl::StrCat(status), HasSubstr("no solver"));
  }
}

std::vector<std::string> FailuresOf(const Report &report) {
  std::vector<std::string> failures;
  for (const FunctionReport &function : report.functions) {
    failures.insert(failures.end(), function.failures.begin(),
                    function.failures.end());
  }
  return failures;
}

// Two versions that differ; `before` alone is the same as itself.
struct Versions {
  std::string_view before;
  std::string_view now;
  std::string_view why;
  std::string_view spec = "entry f";
};

class VersionsTest : public testing::TestWithParam<Versions> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(VersionsTest, AreNotTheSame) {
  auto [before, now, why, spec] = GetParam();
  ASSERT_OK_AND_ASSIGN(Report same, CompareTexts(before, before, spec));
  EXPECT_THAT(FailuresOf(same), IsEmpty());
  ASSERT_OK_AND_ASSIGN(Report report, CompareTexts(before, now, spec));
  EXPECT_THAT(FailuresOf(report), Contains(HasSubstr(why)));
  EndsWhereverTheSolverFails(before, now, spec);
}

constexpr std::string_view kOne =
    "define i32 @f(i32 %a) {\nentry:\n  ret i32 1\n}\n";
constexpr std::string_view kNone =
    "define void @f(i32 %a) {\nentry:\n  ret void\n}\n";
constexpr std::string_view kWatched = R"(
define i32 @f(i32 %a, ptr %p) {
entry:
  %b = and i32 %a, 7
  store volatile i32 %b, ptr %p
  ret i32 1
}
)";
constexpr std::string_view kAddsVectors = R"(
define i32 @f(<2 x i32> %a) {
entry:
  %b = add <2 x i32> %a, splat (i32 1)
  %c = extractelement <2 x i32> %b, i32 1
  ret i32 %c
}
)";
constexpr std::string_view kTwoCallees = R"(
define i32 @f(i32 %a, ptr %p, ptr %q) {
entry:
  %c = call i32 @outside(i32 %a, i32 1)
  ret i32 %c
}
)";
constexpr std::string_view kPointer = R"(
define i32 @f(i32 %a, ptr %p, ptr %q) {
entry:
  %c = call i32 %p(i32 %a, i32 1)
  ret i32 %c
}
)";
constexpr std::string_view kOtherPointer = R"(
define i32 @f(i32 %a, ptr %p, ptr %q) {
entry:
  %c = call i32 %q(i32 %a, i32 1)
  ret i32 %c
}
)";
constexpr std::string_view kOneArgument = R"(
define i32 @f(i32 %a, ptr %p, ptr %q) {
entry:
  %c = call i32 @outside(i32 %a)
  ret i32 %c
}
)";
constexpr std::string_view kByte = R"(
define i32 @f(i32 %a, ptr %p, ptr %q) {
entry:
  %c = call i8 @outside(i32 %a, i32 1)
  %d = zext i8 %c to i32
  ret i32 %d
}
)";
constexpr std::string_view kNoCall = R"(
define i32 @f(i32 %a, ptr %p, ptr %q) {
entry:
  ret i32 1
}
)";
// What nobody set is one number, whichever.
constexpr std::string_view kUnset = R"(
define i32 @f() {
entry:
  %x = alloca i32
  %y = load i32, ptr %x
  %c = call i32 @outside(i32 %y, i32 %y)
  ret i32 %c
}
)";
constexpr std::string_view kHalfUnset = R"(
define i32 @f() {
entry:
  %x = alloca i32
  %y = load i32, ptr %x
  %c = call i32 @outside(i32 1, i32 %y)
  ret i32 %c
}
)";
constexpr std::string_view kSetsFive = R"(
define i32 @g(ptr %a) {
entry:
  %held = getelementptr %struct.a, ptr %a, i64 0, i32 1
  %c = load i32, ptr %held
  ret i32 %c
}
define i32 @f(ptr %a) {
entry:
  %held = getelementptr %struct.a, ptr %a, i64 0, i32 1
  store i32 5, ptr %held
  %c = call i32 @g(ptr %a)
  store i32 5, ptr %held
  ret i32 %c
}
)";
constexpr std::string_view kSetsSix = R"(
define i32 @g(ptr %a) {
entry:
  %held = getelementptr %struct.a, ptr %a, i64 0, i32 1
  %c = load i32, ptr %held
  ret i32 %c
}
define i32 @f(ptr %a) {
entry:
  %held = getelementptr %struct.a, ptr %a, i64 0, i32 1
  store i32 6, ptr %held
  %c = call i32 @g(ptr %a)
  store i32 5, ptr %held
  ret i32 %c
}
)";
constexpr std::string_view kSetsGuard = R"(
define i32 @f(ptr %a) {
entry:
  %held = getelementptr %struct.a, ptr %a, i64 0, i32 0
  store i32 7, ptr %held
  ret i32 1
}
)";
constexpr std::string_view kSetTwice = R"(
define i32 @f() {
entry:
  %c = call i32 @outside(i32 1, i32 1)
  ret i32 %c
}
)";
constexpr std::string_view kSetToTwo = R"(
define i32 @f() {
entry:
  %c = call i32 @outside(i32 1, i32 2)
  ret i32 %c
}
)";
constexpr std::string_view kByteResult =
    "define i8 @f(i32 %a) {\nentry:\n  ret i8 1\n}\n";
constexpr std::string_view kCallsG = R"(
define i32 @g(i32 %a) {
entry:
  ret i32 1
}
define i32 @f(i32 %a) {
entry:
  %c = call i32 @g(i32 %a)
  ret i32 1
}
)";
// g is elsewhere.
constexpr std::string_view kCallsAway = R"(
declare i32 @g(i32)
define i32 @f(i32 %a) {
entry:
  %c = call i32 @g(i32 %a)
  ret i32 1
}
)";
// The new g sets a field, or reads it.
constexpr std::string_view kGDoesNothing = R"(
define i32 @g(ptr %a) {
entry:
  ret i32 1
}
define i32 @f(ptr %a) {
entry:
  %c = call i32 @g(ptr %a)
  ret i32 1
}
)";
constexpr std::string_view kGSets = R"(
define i32 @g(ptr %a) {
entry:
  %held = getelementptr %struct.a, ptr %a, i64 0, i32 1
  store i32 5, ptr %held
  ret i32 1
}
define i32 @f(ptr %a) {
entry:
  %c = call i32 @g(ptr %a)
  ret i32 1
}
)";
constexpr std::string_view kGReads = R"(
define i32 @g(ptr %a) {
entry:
  %held = getelementptr %struct.a, ptr %a, i64 0, i32 1
  %c = load i32, ptr %held
  ret i32 %c
}
define i32 @f(ptr %a) {
entry:
  %c = call i32 @g(ptr %a)
  ret i32 1
}
)";
// Two loops after that of an inlined function, and each where the other was.
constexpr std::string_view kTwoLoops = R"(
define i32 @loops(i32 %n) {
entry:
  %at = alloca i32
  store i32 0, ptr %at
  br label %loop
loop:
  %i = load i32, ptr %at
  %next = add i32 %i, 1
  store i32 %next, ptr %at
  %more = icmp ult i32 %next, %n
  br i1 %more, label %loop, label %out
out:
  ret i32 %next
}
define i32 @f(i32 %a) {
entry:
  %b = call i32 @loops(i32 %a)
  %c = icmp eq i32 %a, 7
  br i1 %c, label %first, label %second
first:
  %d = load i32, ptr @variable
  %e = icmp eq i32 %d, 0
  br i1 %e, label %first, label %out
second:
  %g = load i32, ptr @variable
  %h = icmp eq i32 %g, 0
  br i1 %h, label %second, label %out
out:
  ret i32 %b
}
)";
constexpr std::string_view kLoopsSwapped = R"(
define i32 @loops(i32 %n) {
entry:
  %at = alloca i32
  store i32 0, ptr %at
  br label %loop
loop:
  %i = load i32, ptr %at
  %next = add i32 %i, 1
  store i32 %next, ptr %at
  %more = icmp ult i32 %next, %n
  br i1 %more, label %loop, label %out
out:
  ret i32 %next
}
define i32 @f(i32 %a) {
entry:
  %b = call i32 @loops(i32 %a)
  %c = icmp ne i32 %a, 7
  br i1 %c, label %first, label %second
first:
  %d = load i32, ptr @variable
  %e = icmp eq i32 %d, 0
  br i1 %e, label %first, label %out
second:
  %g = load i32, ptr @variable
  %h = icmp eq i32 %g, 0
  br i1 %h, label %second, label %out
out:
  ret i32 %b
}
)";
// Through the first member, which gives memory, or the second.
constexpr std::string_view kFirstMember = R"(
%struct.z = type { ptr, ptr }
define i32 @f(ptr %z) {
entry:
  %member = getelementptr %struct.z, ptr %z, i64 0, i32 0
  %allocate = load ptr, ptr %member
  %first = call ptr %allocate(ptr null, i32 1, i32 8)
  ret i32 1
}
)";
constexpr std::string_view kSecondMember = R"(
%struct.z = type { ptr, ptr }
define i32 @f(ptr %z) {
entry:
  %member = getelementptr %struct.z, ptr %z, i64 0, i32 1
  %allocate = load ptr, ptr %member
  %first = call ptr %allocate(ptr null, i32 1, i32 8)
  ret i32 1
}
)";
constexpr std::string_view kArray = R"(
%struct.g = type { i32 }
define i32 @f(ptr %p, i64 %i) {
entry:
  %c = getelementptr %struct.g, ptr %p, i64 %i
  ret i32 1
}
)";
constexpr std::string_view kArrayOfLarger = R"(
%struct.g = type { i32, i32 }
define i32 @f(ptr %p, i64 %i) {
entry:
  %c = getelementptr %struct.g, ptr %p, i64 %i
  ret i32 1
}
)";

// Below are pairs that once passed as the same.

// For all of the run.
std::string_view Kept(std::string text) {
  static absl::NoDestructor<std::deque<std::string>> kept;
  return kept->emplace_back(std::move(text));
}

std::string_view Joined(std::string_view first, std::string_view second) {
  return Kept(absl::StrCat(first, second));
}

std::string_view Changed(std::string_view text, std::string_view from,
                         std::string_view to) {
  return Kept(absl::StrReplaceAll(text, {{from, to}}));
}

constexpr std::string_view kNearGlobal = R"(
@a = external global i32
define void @g(ptr %p) {
entry:
  ret void
}
define i1 @f(i64 %n) {
entry:
  %p = getelementptr i8, ptr @a, i64 %n
  call void @g(ptr nonnull %p)
  %is_in = icmp ule i64 %n, 4
  ret i1 %is_in
}
)";

// `1 + b` may wrap, so it is not at least 1.
constexpr std::string_view kSumWraps = R"(
define i1 @f(i32 %a, i32 %b) {
entry:
  %few = icmp ule i32 %a, 5
  %c = add i32 1, %b
  %small = icmp ult i32 %c, 10
  %both = and i1 %few, %small
  br i1 %both, label %yes, label %no
yes:
  %sum = add i32 %a, %c
  %less = icmp ult i32 %a, %sum
  ret i1 %less
no:
  ret i1 false
}
)";
constexpr std::string_view kSumDoesNotWrap = R"(
define i1 @f(i32 %a, i32 %b) {
entry:
  %few = icmp ule i32 %a, 5
  %c = add i32 1, %b
  %small = icmp ult i32 %c, 10
  %both = and i1 %few, %small
  br i1 %both, label %yes, label %no
yes:
  ret i1 true
no:
  ret i1 false
}
)";
// The address that is passed is that of an array only in the first turn.
constexpr std::string_view kPassesEach = R"(
declare void @take(ptr, i32)
define void @f(i32 %n) {
entry:
  %area = alloca [10 x i32]
  %i = alloca i32
  store i32 0, ptr %i
  call void @take(ptr %area, i32 0)
  br label %loop
loop:
  %at = load i32, ptr %i
  %wide = zext i32 %at to i64
  %place = getelementptr [10 x i32], ptr %area, i64 0, i64 %wide
  %c = icmp eq i32 %n, 0
  br i1 %c, label %next, label %other
other:
  br label %next
next:
  %d = phi i32 [ 7, %loop ], [ %at, %other ]
  call void @take(ptr %place, i32 %d)
  %after = add i32 %at, 1
  store i32 %after, ptr %i
  %more = icmp ult i32 %after, 10
  br i1 %more, label %loop, label %out
out:
  ret void
}
)";
constexpr std::string_view kReadsNumber = R"(
define i32 @f(ptr %p) {
entry:
  %a = load i8, ptr %p
  %b = zext i8 %a to i32
  ret i32 %b
}
)";
constexpr std::string_view kReadsTruth = R"(
define i32 @f(ptr %p) {
entry:
  %a = load i8, ptr %p, align 1, !range !7, !noundef !8
  %b = zext i8 %a to i32
  ret i32 %b
}
!7 = !{i8 0, i8 2}
!8 = !{}
)";
// It passes the address of a variable, which holds 0 or, in the second call,
// what is left of the first.
constexpr std::string_view kSetsAtFirst = R"(
declare void @llvm.lifetime.start.p0(ptr)
define i32 @reads(ptr %p) {
entry:
  %a = load i32, ptr %p
  ret i32 %a
}
define i32 @g(i1 %k) {
entry:
  %x = alloca i32
  call void @llvm.lifetime.start.p0(ptr %x)
  store i32 0, ptr %x
  br i1 %k, label %yes, label %no
yes:
  store i32 5, ptr %x
  br label %no
no:
  %a = call i32 @reads(ptr %x)
  ret i32 %a
}
define i32 @f() {
entry:
  %a = call i32 @g(i1 true)
  %b = call i32 @g(i1 false)
  ret i32 %b
}
)";
constexpr std::string_view kSetsTwice = R"(
declare void @llvm.lifetime.start.p0(ptr)
define i32 @g(ptr %p) {
entry:
  %a = load i32, ptr %p
  ret i32 %a
}
define i32 @f() {
entry:
  %x = alloca i32
  call void @llvm.lifetime.start.p0(ptr %x)
  store i32 0, ptr %x
  %a = call i32 @g(ptr %x)
  call void @llvm.lifetime.start.p0(ptr %x)
  store i32 0, ptr %x
  %b = call i32 @g(ptr %x)
  ret i32 %b
}
)";
constexpr std::string_view kTakesByte =
    "define i8 @f(i8 zeroext %a) {\nentry:\n  ret i8 1\n}\n";
constexpr std::string_view kGivesByte =
    "define zeroext i8 @f(i8 %a) {\nentry:\n  ret i8 1\n}\n";
constexpr std::string_view kPassesByte =
    "declare void @take(i8)\ndefine void @f(i8 %a) {\nentry:\n"
    "  call void @take(i8 zeroext %a)\n  ret void\n}\n";
constexpr std::string_view kGetsByte =
    "declare i8 @get()\ndefine void @f() {\nentry:\n"
    "  %a = call zeroext i8 @get()\n  ret void\n}\n";
// A field that `g`, called through a pointer, changes.
constexpr std::string_view kChangesThroughPointer = R"(
@table = constant ptr @g
define i32 @g(ptr %s) {
entry:
  %held = getelementptr %struct.a, ptr %s, i64 0, i32 1
  %a = load i32, ptr %held
  %b = add i32 %a, 1
  store i32 %b, ptr %held
  ret i32 1
}
define i32 @through(ptr %s) {
entry:
  %p = load ptr, ptr @table
  %c = call i32 %p(ptr %s)
  ret i32 %c
}
)";
constexpr std::string_view kReadsAfter = R"(
define i32 @f(ptr %s) {
entry:
  %c = call i32 @through(ptr %s)
  %held = getelementptr %struct.a, ptr %s, i64 0, i32 1
  %a = load i32, ptr %held
  ret i32 %a
}
)";
constexpr std::string_view kReadsBefore = R"(
define i32 @f(ptr %s) {
entry:
  %held = getelementptr %struct.a, ptr %s, i64 0, i32 1
  %a = load i32, ptr %held
  %c = call i32 @through(ptr %s)
  ret i32 %a
}
)";
constexpr std::string_view kSmall = R"(
%struct.g = type { i64 }
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
define void @f(ptr %to, ptr %from) {
entry:
  call void @llvm.memcpy.p0.p0.i64(ptr %to, ptr %from, i64 8, i1 false)
  ret void
}
)";
// It copies as much as the struct has now, and that is not what is there.
constexpr std::string_view kLarge = R"(
%struct.g = type { i64, i64 }
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
define void @f(ptr %to, ptr %from) {
entry:
  call void @llvm.memcpy.p0.p0.i64(ptr %to, ptr %from, i64 16, i1 false)
  ret void
}
)";
// The address of a field, that a function reads or not once a loop has ended
// that another function has.
constexpr std::string_view kHeld = R"(
%struct.a = type { i32, i32 }
define i32 @g(i32 %n) {
entry:
  %x = alloca i32
  store i32 0, ptr %x
  br label %loop
loop:
  %i = load i32, ptr %x
  %next = add i32 %i, 1
  store i32 %next, ptr %x
  %more = icmp ult i32 %next, %n
  br i1 %more, label %loop, label %out
out:
  ret i32 %next
}
define i32 @f(ptr %p, i32 %n) {
entry:
  %c = getelementptr %struct.a, ptr %p, i64 0, i32 1
  store i32 7, ptr %c
  br label %calls
calls:
  %x = call i32 @g(i32 %n)
  )";
constexpr std::string_view kEndsHeld = "ret i32 %x\n}\n";
constexpr std::string_view kEndsHeldLoop = R"(%e = icmp ult i32 %x, %k
  br i1 %e, label %calls, label %out
out:
  ret i32 %x
}
)";
constexpr std::string_view kHeldSpec =
    "entry f\ninline g\nfield struct.a 1\napart f calls";
// What a parameter, an argument and a result are said to be.
constexpr std::string_view kSays = R"(
attributes #1 = { nounwind memory(read) "a"="b" }
declare ptr @beyond(ptr)
define ptr @g(ptr %q) {
entry:
  ret ptr %q
}
define ptr @f(ptr %p) {
entry:
  %a = call ptr @beyond(ptr %p)
  %b = call ptr @g(ptr %a)
  ret ptr %b
}
)";

// A promise is of a call with its arguments, where it is.
constexpr std::string_view kPure = R"(
attributes #1 = { memory(none) }
define i32 @g(ptr %p, i32 %w) #1 {
entry:
  ret i32 0
}
define i32 @f(ptr %p) {
entry:
  %x = alloca i32
  store i32 2, ptr %x
  %a = call i32 @g(ptr %p, i32 0)
  %b = call i32 @g(ptr %x, i32 0)
  %field = getelementptr %struct.a, ptr %p, i64 0, i32 1
  store i32 4, ptr %field
  store i32 1, ptr %p
  store i32 3, ptr %x
  ret i32 %a
}
)";

constexpr std::string_view kGivesProduct = R"(
%struct.z = type { ptr, ptr }
define void @f(ptr %z, i64 %a) {
entry:
  %member = getelementptr %struct.z, ptr %z, i64 0, i32 0
  %allocate = load ptr, ptr %member
  %area = call ptr %allocate(i64 %a, i64 8)
  ret void
}
)";
constexpr std::string_view kPassesOne = R"(
declare i32 @calls(ptr)
define i32 @g(i32 %a) {
entry:
  ret i32 1
}
define i32 @f() {
entry:
  %a = call i32 @calls(ptr @g)
  ret i32 %a
}
)";
// The predicate computes an address, and says nothing.
constexpr std::string_view kExtent = R"(
%struct.z = type { ptr, ptr }
define i32 @points(ptr %z, i64 %k) {
entry:
  %member = getelementptr %struct.z, ptr %z, i64 0, i32 0
  %area = load ptr, ptr %member
  %at = getelementptr inbounds i8, ptr %area, i64 %k
  ret i32 1
}
)";
// It copies from there to a variable.
constexpr std::string_view kExtentOfCopy = R"(
%struct.z = type { ptr, ptr }
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
define i32 @points(ptr %z, i64 %k) {
entry:
  %x = alloca [100 x i8]
  %member = getelementptr %struct.z, ptr %z, i64 0, i32 0
  %area = load ptr, ptr %member
  call void @llvm.memcpy.p0.p0.i64(ptr %x, ptr %area, i64 %k, i1 false)
  ret i32 1
}
)";
constexpr std::string_view kGivesAll = R"(
define i64 @f(ptr %z, i64 %k) {
entry:
  %c = icmp eq i64 %k, 3
  br i1 %c, label %one, label %two
one:
  br label %two
two:
  %is_null = icmp eq ptr %z, null
  ret i64 %k
}
)";
constexpr std::string_view kGivesTenAtMost = R"(
define i64 @f(ptr %z, i64 %k) {
entry:
  %c = icmp eq i64 %k, 3
  br i1 %c, label %one, label %two
one:
  br label %two
two:
  %is_null = icmp eq ptr %z, null
  %more = icmp ugt i64 %k, 10
  %a = select i1 %more, i64 0, i64 %k
  ret i64 %a
}
)";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Check, VersionsTest,
    testing::Values(
        // An element of a vector, where the solver may fail, too.
        Versions{kAddsVectors, Changed(kAddsVectors, "add <", "add nsw <"),
                 "add nsw"},
        // A number less than 0 does not fit.
        Versions{"define i32 @f(i32 %a) {\nentry:\n"
                 "  %w = sext i32 %a to i64\n"
                 "  %c = trunc i64 %w to i32\n  ret i32 %c\n}\n",
                 "define i32 @f(i32 %a) {\nentry:\n"
                 "  %w = sext i32 %a to i64\n"
                 "  %c = trunc nuw i64 %w to i32\n  ret i32 %c\n}\n",
                 "may do what is not defined"},
        Versions{kOne, "", "only one version has it"},
        Versions{kOne,
                 "define i32 @f(i32 %a, i32 %b) {\nentry:\n  ret i32 1\n}\n",
                 "another number of parameters"},
        Versions{kOne, "define i32 @f(i64 %a) {\nentry:\n  ret i32 1\n}\n",
                 "another type of a parameter"},
        Versions{kOne, kNone, "only one has a result"},
        Versions{kNone, kOne, "only one has a result"},
        Versions{kTwoCallees, kPointer,
                 "the old one calls outside, the new one a pointer"},
        Versions{kPointer, kTwoCallees,
                 "the old one calls a pointer, the new one outside"},
        Versions{kPointer, kOtherPointer,
                 "the old one calls a pointer, the new one a pointer"},
        Versions{kTwoCallees, kOneArgument, "the old one calls outside"},
        Versions{kTwoCallees, kByte, "the old one calls outside"},
        Versions{kTwoCallees, kNoCall, "they do other things"},
        Versions{kUnset, kHalfUnset, "argument 1 of outside differs"},
        Versions{kUnset, kSetToTwo, "argument 1 of outside differs"},
        Versions{kOne, kByteResult, "another type of the result"},
        Versions{kCallsG, kCallsAway, "only one version has it"},
        Versions{kCallsAway, kCallsG, "only one version has it"},
        Versions{kCallsG, kCallsAway, "they do other things",
                 "entry f\ninline g"},
        Versions{kTwoLoops, kLoopsSwapped,
                 "a loop that the versions do not share",
                 "entry f\ninline loops"},
        Versions{kGDoesNothing, kGSets, "struct.a.1 differs at the end",
                 "entry f\nfield struct.a 1"},
        Versions{kGDoesNothing, kGReads, "the results differ",
                 "entry f\nfield struct.a 1"},
        Versions{kFirstMember, kSecondMember,
                 "the old one calls a pointer, the new one a pointer",
                 "entry f\nallocator struct.z 0 1 2"},
        Versions{kSetsFive, kSetsSix, "struct.a.1 differs at a call of g",
                 "entry f\nfield struct.a 1"},
        Versions{kSumWraps, kSumDoesNotWrap, "the results differ"},
        Versions{kPassesEach,
                 Changed(kPassesEach, "i64 0, i64 %wide", "i64 0, i64 0"),
                 "argument 0 of take differs"},
        Versions{kReadsNumber, kReadsTruth, "may do what is not defined"},
        Versions{kSetsAtFirst, Changed(kSetsAtFirst, "store i32 0, ptr %x", ""),
                 "the memory differs", "entry f\ninline g\ninline reads"},
        Versions{kSetsTwice,
                 Changed(kSetsTwice, "  store i32 0, ptr %x\n  %b", "  %b"),
                 "the results differ", "entry f\ninline g"},
        Versions{kTakesByte, Changed(kTakesByte, "zeroext", "signext"),
                 "another type of a parameter"},
        Versions{kGivesByte, Changed(kGivesByte, "zeroext", "signext"),
                 "another type of the result"},
        Versions{kPassesByte, Changed(kPassesByte, "zeroext", "signext"),
                 "argument 0 of take differs"},
        Versions{kGetsByte, Changed(kGetsByte, "zeroext", "signext"),
                 "the old one calls get"},
        Versions{Joined(kChangesThroughPointer, kReadsAfter),
                 Joined(kChangesThroughPointer, kReadsBefore),
                 "the results differ", "entry f\nfield struct.a 1"},
        Versions{kPassesOne, Changed(kPassesOne, "ret i32 1", "ret i32 2"),
                 "the results differ", "entry f\ninline g"},
        Versions{Joined(kExtent, kGivesAll), Joined(kExtent, kGivesTenAtMost),
                 "the results differ",
                 "entry f\nfield struct.z 0 extent 10\n"
                 "holds f points two"},
        Versions{kPure,
                 Changed(kPure, "%b = call i32 @g(ptr %x, i32 0)",
                         "%b = call i32 @g(ptr %x, i32 1)"),
                 "may do what is not defined", "entry f\ninline g"},
        Versions{kPure,
                 Changed(kPure, "ret i32 %a",
                         "%c = call i32 @g(ptr %p, i32 0)\n  ret i32 %a"),
                 "may do what is not defined", "entry f\ninline g"},
        Versions{kPure,
                 Changed(kPure, "store i32 1, ptr %p",
                         "%c = call i32 @g(ptr %p, i32 0)\n"
                         "  store i32 1, ptr %p"),
                 "may do what is not defined",
                 "entry f\ninline g\nfield struct.a 1"},
        Versions{kPure,
                 Changed(kPure, "ret i32 %a",
                         "store i32 5, ptr %p\n"
                         "  %c = call i32 @g(ptr %x, i32 0)\n  ret i32 %a"),
                 "may do what is not defined", "entry f\ninline g"},
        // The volatile uses are the same, though not written so.
        Versions{kWatched,
                 Changed(Changed(kWatched, "and i32 %a, 7", "urem i32 %a, 8"),
                         "ret i32 1", "ret i32 2"),
                 "the results differ"},
        Versions{"define void @f(float %a) {\nentry:\n  ret void\n}\n",
                 "define void @f(double %a) {\nentry:\n  ret void\n}\n",
                 "another type of a parameter"},
        Versions{"define void @f({ i8, i16 } %a) {\nentry:\n  ret void\n}\n",
                 "define void @f(<{ i8, i16 }> %a) {\nentry:\n  ret void\n}\n",
                 "another type of a parameter"},
        // Numbers of other kinds are given in other registers.
        Versions{"define void @f(i64 %a) {\nentry:\n  ret void\n}\n",
                 "define void @f(double %a) {\nentry:\n  ret void\n}\n",
                 "another type of a parameter"},
        Versions{"define void @f(i64 %a) {\nentry:\n  ret void\n}\n",
                 "define void @f(ptr byval(i64) %a) {\nentry:\n  ret void\n}\n",
                 "another type of a parameter"},
        Versions{"define void @f(ptr byval(i64) %a) {\nentry:\n  ret void\n}\n",
                 "define void @f(ptr %a) {\nentry:\n  ret void\n}\n",
                 "another type of a parameter"},
        Versions{"define void @f({ i32, i32 } %a) {\nentry:\n  ret void\n}\n",
                 "define void @f({ i16, i48 } %a) {\nentry:\n  ret void\n}\n",
                 "another type of a parameter"},
        // Of what a function takes any number of, its type says nothing.
        Versions{"declare void @many(i32, ...)\n"
                 "define void @f(i32 %a) {\nentry:\n"
                 "  call void (i32, ...) @many(i32 %a, i32 2)\n"
                 "  ret void\n}\n",
                 "declare void @many(i32, ...)\n"
                 "define void @f(i32 %a) {\nentry:\n"
                 "  call void (i32, ...) @many(i32 %a, i64 2)\n"
                 "  ret void\n}\n",
                 "argument 1 of many differs"},
        Versions{"define void @f(<2 x i32> %a) {\nentry:\n  ret void\n}\n",
                 "define void @f(<4 x i16> %a) {\nentry:\n  ret void\n}\n",
                 "another type of a parameter"},
        Versions{"define float @f(i32 %a) {\nentry:\n"
                 "  %b = bitcast i32 %a to float\n  ret float %b\n}\n",
                 "define i32 @f(i32 %a) {\nentry:\n  ret i32 %a\n}\n",
                 "another type of the result"},
        Versions{kSays, Changed(kSays, "@f(ptr %p)", "@f(ptr noalias %p)"),
                 "another type of a parameter", "entry f\ninline g"},
        Versions{kSays,
                 Changed(kSays, "define ptr @f", "define nonnull ptr @f"),
                 "another type of the result", "entry f\ninline g"},
        Versions{kSays,
                 Changed(kSays, "@beyond(ptr %p)", "@beyond(ptr nonnull %p)"),
                 "argument 0 of beyond differs", "entry f\ninline g"},
        Versions{kSays,
                 Changed(kSays, "call ptr @beyond", "call nonnull ptr @beyond"),
                 "the old one calls beyond", "entry f\ninline g"},
        Versions{Joined(kExtentOfCopy, kGivesAll),
                 Joined(kExtentOfCopy, kGivesTenAtMost), "the results differ",
                 "entry f\nfield struct.z 0 extent 10\n"
                 "holds f points two"},
        Versions{kSays, Changed(kSays, "@beyond(ptr)", "@beyond(ptr) #1"),
                 "promises more of beyond", "entry f\ninline g"},
        Versions{kSays, Changed(kSays, "@beyond(ptr %p)", "@beyond(ptr %p) #1"),
                 "promises more of beyond", "entry f\ninline g"},
        Versions{kSays, Changed(kSays, "@f(ptr %p)", "@f(ptr %p) #1"),
                 "the new version promises more", "entry f\ninline g"},
        Versions{kSays, Changed(kSays, "@g(ptr %q)", "@g(ptr %q) #1"),
                 "may do what is not defined", "entry f\ninline g"},
        Versions{kSays, Changed(kSays, "@g(ptr %a)", "@g(ptr %a) #1"),
                 "may do what is not defined", "entry f\ninline g"},
        Versions{kSays, Changed(kSays, "@g(ptr %a)", "@g(ptr noalias %a)"),
                 "may do what is not defined", "entry f\ninline g"},
        Versions{kSays, Changed(kSays, "call ptr @g", "call noalias ptr @g"),
                 "may do what is not defined", "entry f\ninline g"},
        // That an address is not null does not say that it is in `@a`.
        Versions{kNearGlobal, Changed(kNearGlobal, "i1 %is_in", "i1 true"),
                 "the results differ", "entry f\ninline g"},
        // Nor of what has no size: a function, or what only one version has.
        Versions{Changed(kNearGlobal, "@a = external global i32",
                         "declare void @a()"),
                 Changed(Changed(kNearGlobal, "@a = external global i32",
                                 "declare void @a()"),
                         "i1 %is_in", "i1 true"),
                 "the results differ", "entry f\ninline g"},
        Versions{Changed(kNearGlobal, "@a", "@b"),
                 Changed(kNearGlobal, "i1 %is_in", "i1 true"),
                 "the results differ", "entry f\ninline g"},
        Versions{kSays, Changed(kSays, "@g(ptr %q)", "@g(ptr nonnull %q)"),
                 "may do what is not defined", "entry f\ninline g"},
        Versions{
            kSays,
            Changed(kSays, "define ptr @g", "define dereferenceable(8) ptr @g"),
            "may do what is not defined", "entry f\ninline g"}));

struct Same {
  std::string_view before;
  std::string_view now;
  std::string_view spec = "entry f";
};

class SameTest : public testing::TestWithParam<Same> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(SameTest, IsProven) {
  auto [before, now, spec] = GetParam();
  ASSERT_OK_AND_ASSIGN(Report report, CompareTexts(before, now, spec));
  EXPECT_THAT(FailuresOf(report), IsEmpty());
  EndsWhereverTheSolverFails(before, now, spec);
}

// No `a` is more than 5 and less than 3, so what is done then is never done.
constexpr std::string_view kNever = R"(
define i32 @f(i32 %a) {
entry:
  %more = icmp ugt i32 %a, 5
  br i1 %more, label %large, label %end
large:
  %less = icmp ult i32 %a, 3
  br i1 %less, label %never, label %end
end:
  ret i32 1
never:
  )";
constexpr std::string_view kCallNever =
    "%c = call i32 @outside(i32 1, i32 1)\n  ret i32 %c\n}\n";
constexpr std::string_view kOtherCallNever =
    "%c = call i32 @another(i32 1, i32 1)\n  ret i32 %c\n}\n";
constexpr std::string_view kLoopNever =
    "br label %loop\nloop:\n  br i1 %less, label %loop, label %out\n"
    "out:\n  ret i32 2\n}\n";

// Its shift is never defined, so what it does then is not said. Only the solver
// finds that.
constexpr std::string_view kUndefined = R"(
define i32 @f(i32 %a) {
entry:
  %far = or i32 %a, 32
  %none = shl i32 1, %far
  %c = call i32 @outside(i32 1, i32 1)
  ret i32 %c
}
)";
constexpr std::string_view kOneCall = R"(
define i32 @f(i32 %a) {
entry:
  %c = call i32 @another(i32 1, i32 1)
  ret i32 %c
}
)";
constexpr std::string_view kProduct = R"(
define i32 @f(i32 %a) {
entry:
  %b = mul nuw i32 %a, 3
  ret i32 7
}
)";
// The way to `next` meets another from a block without a name of its own.
constexpr std::string_view kNumbered = R"(
define i32 @f(i32 %a) {
entry:
  %c = icmp eq i32 %a, 0
  br i1 %c, label %a., label %7
a.:
  br label %7
7:
  %d = icmp eq i32 %a, 1
  br i1 %d, label %one, label %a..
one:
  br label %a..
a..:
  ret i32 %a
}
)";
// Both have the variable `here`, and only the old one `before`.
constexpr std::string_view kTwoVariables = R"(
define i32 @f(i32 %a) {
entry:
  %before = alloca i32
  %here = alloca i32
  store i32 0, ptr %before
  store i32 0, ptr %here
  %c = icmp eq i32 %a, 0
  br i1 %c, label %one, label %two
one:
  br label %two
two:
  %d = load i32, ptr %here
  ret i32 %d
}
)";
constexpr std::string_view kOneVariable = R"(
define i32 @f(i32 %a) {
entry:
  %here = alloca i32
  store i32 0, ptr %here
  %c = icmp eq i32 %a, 0
  br i1 %c, label %one, label %two
one:
  br label %two
two:
  %d = load i32, ptr %here
  ret i32 %d
}
)";
// What was a variable is a register of its name.
constexpr std::string_view kVariable = R"(
define i32 @f(i32 %a) {
entry:
  %x = alloca i32
  %b = add i32 %a, 1
  store i32 %b, ptr %x
  %c = icmp eq i32 %a, 0
  br i1 %c, label %one, label %two
one:
  br label %two
two:
  %d = load i32, ptr %x
  ret i32 %d
}
)";
constexpr std::string_view kRegister = R"(
define i32 @f(i32 %a) {
entry:
  %x = add i32 %a, 1
  %c = icmp eq i32 %a, 0
  br i1 %c, label %one, label %two
one:
  br label %two
two:
  ret i32 %x
}
)";
// Variables that are no small structs of numbers.
constexpr std::string_view kLargeVariables = R"(
%struct.nine = type { i8, i8, i8, i8, i8, i8, i8, i8, i8 }
%struct.outer = type { i32, %struct.a }
define i32 @f(i32 %a) {
entry:
  %x = alloca %struct.nine
  %y = alloca %struct.outer
  %z = alloca %struct.a
  %last = getelementptr %struct.nine, ptr %x, i64 0, i32 8
  store i8 3, ptr %last
  %deep = getelementptr %struct.outer, ptr %y, i64 0, i32 1, i32 1
  store i32 %a, ptr %deep
  %second = getelementptr %struct.a, ptr %z, i64 0, i32 1
  store i32 %a, ptr %second
  %c = icmp eq i32 %a, 0
  br i1 %c, label %one, label %two
one:
  br label %two
two:
  %d = load i32, ptr %deep
  %e = load i32, ptr %second
  %g = load i8, ptr %last
  %h = zext i8 %g to i32
  %i = add i32 %d, %e
  %j = add i32 %h, %i
  ret i32 %j
}
)";
// The loop is in a function that the old one calls itself, and the new one
// through another.
constexpr std::string_view kLoops = R"(
define i32 @loops(i32 %n) {
entry:
  %at = alloca i32
  store i32 0, ptr %at
  br label %loop
loop:
  %i = load i32, ptr %at
  %next = add i32 %i, 1
  store i32 %next, ptr %at
  %more = icmp ult i32 %next, %n
  br i1 %more, label %loop, label %out
out:
  ret i32 %next
}
)";
constexpr std::string_view kCallsLoop = R"(
define i32 @f(i32 %a) {
entry:
  %c = call i32 @loops(i32 %a)
  ret i32 %c
}
)";
constexpr std::string_view kCallsThrough = R"(
define i32 @through(i32 %n) {
entry:
  %unused = alloca i32
  %c = call i32 @loops(i32 %n)
  ret i32 %c
}
define i32 @f(i32 %a) {
entry:
  %c = call i32 @through(i32 %a)
  ret i32 %c
}
)";
// A field of p that is 1 in the old version and 2 in the new one where ways
// meet, and 3 in both at the end. A pointer is null all the time.
constexpr std::string_view kField = R"(
define i32 @f(ptr %p, ptr %q, i32 %a) {
entry:
  %null = alloca ptr
  %again = alloca ptr
  store ptr null, ptr %null
  store ptr %p, ptr %again
  %held = getelementptr %struct.a, ptr %p, i64 0, i32 1
  store i32 1, ptr %held
  %c = icmp eq i32 %a, 0
  br i1 %c, label %one, label %two
one:
  br label %two
two:
  %d = load ptr, ptr %null
  store ptr %d, ptr %q
  %e = load ptr, ptr %again
  %same = icmp eq ptr %e, %p
  %g = zext i1 %same to i32
  %held.again = getelementptr %struct.a, ptr %p, i64 0, i32 1
  store i32 3, ptr %held.again
  ret i32 %g
}
)";
// At `two` the field is 5 from one side and what `a` is from the other.
constexpr std::string_view kFieldOfTwoWays = R"(
define i32 @f(ptr %p, i32 %a) {
entry:
  %held = getelementptr %struct.a, ptr %p, i64 0, i32 1
  store i32 5, ptr %held
  %c = icmp eq i32 %a, 0
  br i1 %c, label %two, label %one
one:
  %more = add i32 %a, %a
  %square = mul i32 %more, %a
  store i32 %square, ptr %held
  br label %two
two:
  %again = getelementptr %struct.a, ptr %p, i64 0, i32 1
  %d = load i32, ptr %again
  ret i32 %d
}
)";
// It is what %b is from the one side only.
constexpr std::string_view kFieldIsRegister = R"(
define i32 @f(ptr %p, i32 %a, i32 %b) {
entry:
  %held = getelementptr %struct.a, ptr %p, i64 0, i32 1
  store i32 %b, ptr %held
  %c = icmp eq i32 %a, 0
  br i1 %c, label %two, label %one
one:
  store i32 %a, ptr %held
  br label %two
two:
  %again = getelementptr %struct.a, ptr %p, i64 0, i32 1
  %d = load i32, ptr %again
  %e = add i32 %d, %b
  ret i32 %e
}
)";
// The kind is not said to be a number at `loop`.
constexpr std::string_view kCountsUnknown = R"(
define i32 @f(i32 %kind, i32 %size) {
entry:
  %at = alloca i32
  store i32 %size, ptr %at
  br label %loop
loop:
  %i = load i32, ptr %at
  %next = add i32 %i, 1
  store i32 %next, ptr %at
  %more = icmp ult i32 %next, 9
  br i1 %more, label %loop, label %out
out:
  ret i32 %next
}
)";
// The same numbers, which only the solver finds, in memory, in variables and in
// what is given.
constexpr std::string_view kSums = R"(
define i32 @f(ptr %p, i32 %a) {
entry:
  %at = alloca i32
  %pair = alloca %struct.a
  %sum = add i32 %a, 0
  store i32 %sum, ptr %at
  store i32 %sum, ptr %p
  %first = getelementptr %struct.a, ptr %pair, i64 0, i32 0
  store i32 %sum, ptr %first
  br label %loop
loop:
  %i = load i32, ptr %at
  %j = load i32, ptr %first
  %same = icmp eq i32 %i, %j
  %next = add i32 %i, 3
  store i32 %next, ptr %at
  store i32 %next, ptr %first
  store i32 %next, ptr %p
  %c = call i32 @outside(i32 %next, i32 1)
  %more = icmp ult i32 %c, 9
  br i1 %more, label %loop, label %out
out:
  ret i32 %next
}
)";
constexpr std::string_view kOtherSums = R"(
define i32 @f(ptr %p, i32 %a) {
entry:
  %at = alloca i32
  %pair = alloca %struct.a
  %low = and i32 %a, 255
  %high = and i32 %a, -256
  %sum = add i32 %low, %high
  store i32 %sum, ptr %at
  store i32 %sum, ptr %p
  %first = getelementptr %struct.a, ptr %pair, i64 0, i32 0
  store i32 %sum, ptr %first
  br label %loop
loop:
  %i = load i32, ptr %at
  %j = load i32, ptr %first
  %same = icmp eq i32 %i, %j
  %next.low = and i32 %i, 255
  %next.high = and i32 %i, -256
  %next.sum = add i32 %next.low, %next.high
  %next = add i32 %next.sum, 3
  store i32 %next, ptr %at
  store i32 %next, ptr %first
  store i32 %next, ptr %p
  %c = call i32 @outside(i32 %next, i32 1)
  %more = icmp ult i32 %c, 9
  br i1 %more, label %loop, label %out
out:
  ret i32 %next
}
)";
constexpr std::string_view kFollows = R"(
define i32 @is_below(i32 %b) {
entry:
  %c = icmp ult i32 %b, 4
  %d = zext i1 %c to i32
  ret i32 %d
}
define i32 @is_below_too(i32 %b) {
entry:
  %x = xor i32 %b, 1
  %c = icmp ult i32 %x, 4
  %d = zext i1 %c to i32
  ret i32 %d
}
define i32 @f(i32 %a) {
entry:
  %b = alloca i32
  %low = and i32 %a, 3
  store i32 %low, ptr %b
  %c = icmp eq i32 %a, 0
  br i1 %c, label %one, label %two
one:
  br label %two
two:
  %held = load i32, ptr %b
  ret i32 %held
}
)";
// Of g, the proof of `none` has no place at `one` once the new version checks
// `n` first, and that of `some` has.
constexpr std::string_view kTwoCallers = R"(
define i32 @is_some(i32 %n) {
entry:
  %c = icmp ne i32 %n, 0
  %d = zext i1 %c to i32
  ret i32 %d
}
define i32 @g(i32 %n) {
entry:
  %z = icmp eq i32 0, 1
  br i1 %z, label %out, label %one
one:
  %i = phi i32 [ 0, %entry ], [ %j, %turn ]
  %c = icmp ult i32 %i, %n
  br i1 %c, label %turn, label %out
turn:
  %j = add i32 %i, 1
  %r = call i32 @outside(i32 %i, i32 %i)
  br label %one
out:
  ret i32 1
}
define i32 @none() {
entry:
  %r = call i32 @g(i32 0)
  ret i32 %r
}
define i32 @some(i32 %n) {
entry:
  %c = icmp eq i32 %n, 0
  br i1 %c, label %out, label %calls
calls:
  %r = call i32 @g(i32 %n)
  ret i32 %r
out:
  ret i32 1
}
define i32 @never() {
entry:
  ret i32 1
}
)";
// Nothing reads the `n` of g from `two` on, and its caller has another one.
constexpr std::string_view kReadNoMore = R"(
define i32 @is_some(i32 %n) {
entry:
  %c = icmp ne i32 %n, 0
  %d = zext i1 %c to i32
  ret i32 %d
}
define i32 @g(i32 %n) {
entry:
  %c = icmp eq i32 %n, 0
  br i1 %c, label %one, label %two
one:
  br label %two
two:
  ret i32 1
}
define i32 @f(i32 %n) {
entry:
  %r = call i32 @g(i32 0)
  ret i32 %n
}
)";
constexpr std::string_view kGSetsGuard = R"(
define i32 @g(ptr %a) {
entry:
  %held = getelementptr %struct.a, ptr %a, i64 0, i32 0
  store i32 7, ptr %held
  ret i32 1
}
define i32 @f(ptr %a) {
entry:
  %c = call i32 @g(ptr %a)
  ret i32 %c
}
)";
// g reads one field, and writes none that the other depends on.
constexpr std::string_view kReadsGuarded = R"(
define i32 @g(ptr %a) {
entry:
  %held = getelementptr %struct.a, ptr %a, i64 0, i32 0
  %c = load i32, ptr %held
  %d = call i32 @outside(i32 %c, i32 1)
  ret i32 %d
}
define i32 @f(ptr %a) {
entry:
  %held = getelementptr %struct.a, ptr %a, i64 0, i32 0
  store i32 7, ptr %held
  %c = call i32 @g(ptr %a)
  ret i32 %c
}
)";
// What an allocator gives is written, and is as large as is said.
// A struct that is given and returned as it is.
constexpr std::string_view kStructs = R"(
define { i64, i32 } @g({ i64, i32 } %x) {
entry:
  %a = extractvalue { i64, i32 } %x, 1
  %b = add i32 %a, 1
  %y = insertvalue { i64, i32 } %x, i32 %b, 1
  ret { i64, i32 } %y
}
define i32 @f({ i64, i32 } %x) {
entry:
  %y = call { i64, i32 } @g({ i64, i32 } %x)
  %a = extractvalue { i64, i32 } %y, 1
  ret i32 %a
}
)";
constexpr std::string_view kNoStructs = R"(
define { i64, i32 } @g({ i64, i32 } %x) {
entry:
  %a = extractvalue { i64, i32 } %x, 0
  %b = extractvalue { i64, i32 } %x, 1
  %c = add i32 %b, 1
  %y = insertvalue { i64, i32 } undef, i64 %a, 0
  %z = insertvalue { i64, i32 } %y, i32 %c, 1
  ret { i64, i32 } %z
}
define i32 @f({ i64, i32 } %x) {
entry:
  %a = extractvalue { i64, i32 } %x, 1
  %b = add i32 %a, 1
  ret i32 %b
}
)";
// `retval` is `result` where it is first seen at `both`, and has no number yet
// on the other way there: it is still the same in both versions.
constexpr std::string_view kNotAlwaysSet = R"(
define i32 @f(i32 %a) {
entry:
  %result = alloca i32
  %retval = alloca i32
  %way = alloca i32
  %b = call i32 @outside(i32 %a, i32 1)
  store i32 %b, ptr %result
  %c = icmp ne i32 %b, 0
  br i1 %c, label %leaves, label %goes_on
leaves:
  store i32 %b, ptr %retval
  store i32 1, ptr %way
  br label %both
goes_on:
  store i32 0, ptr %way
  br label %both
both:
  %d = load i32, ptr %way
  %e = icmp eq i32 %d, 0
  br i1 %e, label %last, label %return
last:
  %g = load i32, ptr %result
  store i32 %g, ptr %retval
  br label %return
return:
  %h = load i32, ptr %retval
  ret i32 %h
}
)";
constexpr std::string_view kAllocates = R"(
%struct.z = type { ptr, ptr }
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
define i32 @f(ptr %z, ptr %from) {
entry:
  %member = getelementptr %struct.z, ptr %z, i64 0, i32 0
  %allocate = load ptr, ptr %member
  %first = call ptr %allocate(ptr null, i32 1, i32 8)
  %one = icmp eq ptr %first, null
  br i1 %one, label %none, label %some
none:
  ret i32 0
some:
  %member.2 = getelementptr %struct.z, ptr %z, i64 0, i32 0
  %allocate.2 = load ptr, ptr %member.2
  %second = call ptr %allocate.2(ptr null, i32 1, i32 8)
  %two = icmp eq ptr %second, null
  br i1 %two, label %none, label %both
both:
  call void @llvm.memcpy.p0.p0.i64(ptr %second, ptr %from, i64 8, i1 false)
  %held = getelementptr %struct.z, ptr %z, i64 0, i32 1
  store ptr %second, ptr %held
  ret i32 1
}
)";
constexpr std::string_view kPredicatesOfCalls = R"(
define i32 @g(i32 %x, i32 %y) {
entry:
  ret i32 %x
}
define i32 @f(i32 %a) {
entry:
  %b = add i32 %a, 1
  %c = call i32 @g(i32 1, i32 %b)
  ret i32 %c
}
define i32 @one_and_two(i32 %x, i32 %y) {
entry:
  %c = icmp eq i32 %x, 1
  %d = icmp eq i32 %y, 2
  %e = and i1 %c, %d
  %g = zext i1 %e to i32
  ret i32 %g
}
define i32 @is_one(i32 %x, i32 %y) {
entry:
  %c = icmp eq i32 %x, 1
  br i1 %c, label %yes, label %no
yes:
  ret i32 1
no:
  ret i32 0
}
define i32 @is_small(i32 %a) {
entry:
  %c = icmp ult i32 %a, 5
  br i1 %c, label %yes, label %no
yes:
  ret i32 1
no:
  ret i32 0
}
define i32 @of_other(i32 %b) {
entry:
  ret i32 1
}
)";

constexpr std::string_view kCounts = R"(
define i32 @f(i32 %kind, i32 %size) {
entry:
  %at = alloca i32
  %area = alloca [4 x i8]
  store i32 0, ptr %at
  store i8 7, ptr %area
  br label %loop
loop:
  %i = load i32, ptr %at
  %more = icmp ult i32 %i, 3
  br i1 %more, label %body, label %end
body:
  %next = add i32 %i, 1
  store i32 %next, ptr %at
  br label %loop
end:
  %c = load i8, ptr %area
  %d = zext i8 %c to i32
  ret i32 %d
}
)";
// Calls g(1, a) and g(3, a).
constexpr std::string_view kKinds = R"(
define i32 @g(i32 %kind, i32 %x) {
entry:
  ret i32 %x
}
define i32 @f(i32 %a) {
entry:
  %c = call i32 @g(i32 1, i32 %a)
  %d = call i32 @g(i32 3, i32 %c)
  ret i32 %d
}
)";

std::string Never(std::string_view what) { return absl::StrCat(kNever, what); }

// Knows nothing, and counts the long questions.
class UnsureSolver : public Solver {
 public:
  UnsureSolver() : Solver(Z3_PATH) {}
  absl::StatusOr<Answer> Ask(const std::string & /*question*/,
                             Effort effort) override {
    if (effort == Effort::kLong) ++long_questions;
    return Answer::kUnknown;
  }
  int long_questions = 0;
};

// Has no answer to what is of `%b`.
class PuzzledSolver : public Solver {
 public:
  PuzzledSolver() : Solver(Z3_PATH) {}
  absl::StatusOr<Answer> Ask(const std::string &question,
                             Effort effort) override {
    if (absl::StrContains(question, "; b!")) return Answer::kUnknown;
    return Solver::Ask(question, effort);
  }
};

// What is asked, or found without the solver, after the question that had no
// answer does not change what is said of that one.
TEST(CheckTest, EachFailureIsToldWithItsOwnAnswer) {
  constexpr std::string_view kNoAnswer = "(the solver has no answer)";
  auto failures = [](std::string_view more,
                     std::string_view result) -> absl::StatusOr<std::string> {
    auto program = [](std::string_view adds, std::string_view returns) {
      return absl::StrCat("define i32 @f(i32 %a, i32 %b) {\nentry:\n", adds,
                          "  ret i32 ", returns, "\n}\n");
    };
    ASSIGN_OR_RETURN(Module before, ParseModule(program("", "%a")));
    ASSIGN_OR_RETURN(Module now, ParseModule(program(more, result)));
    ASSIGN_OR_RETURN(Spec spec, ParseSpec("entry f"));
    PuzzledSolver solver;
    ASSIGN_OR_RETURN(Report report, Compare(before, now, spec, solver,
                                            {.all_failures = true}));
    return absl::StrJoin(FailuresOf(report), "\n");
  };
  // That something comes here has an answer, but not whether `%b` is 0.
  ASSERT_OK_AND_ASSIGN(std::string found,
                       failures("  %c = udiv i32 1, %b\n", "%a"));
  EXPECT_THAT(found, HasSubstr("may do what is not defined"));
  EXPECT_THAT(found, HasSubstr(kNoAnswer));
  // Nor whether what is called is the same.
  constexpr std::string_view kCalls =
      "define void @f(ptr %a, ptr %b) {\nentry:\n"
      "  call void %a()\n  ret void\n}\n";
  ASSERT_OK_AND_ASSIGN(Module before, ParseModule(kCalls));
  ASSERT_OK_AND_ASSIGN(Module now, ParseModule(absl::StrReplaceAll(
                                       kCalls, {{"void %a()", "void %b()"}})));
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("entry f"));
  PuzzledSolver solver;
  ASSERT_OK_AND_ASSIGN(Report report, Compare(before, now, spec, solver, {}));
  EXPECT_THAT(FailuresOf(report),
              ElementsAre(AllOf(HasSubstr("the old one calls a pointer"),
                                HasSubstr(kNoAnswer))));
  // That only one has a volatile use is seen without a question.
  ASSERT_OK_AND_ASSIGN(
      found,
      failures("  %p = alloca i32\n  store volatile i32 1, ptr %p\n", "%b"));
  EXPECT_THAT(found, HasSubstr(absl::StrCat("the results differ: a!1 and b!2 ",
                                            kNoAnswer)));
  EXPECT_THAT(found, EndsWith("the memory differs at the end"));
}

TEST(CheckTest, WhetherAPathIsPossibleIsAShortQuestion) {
  ASSERT_OK_AND_ASSIGN(
      Module before,
      ParseModule(absl::StrCat(
          kDeclared, "define i32 @f(i32 %a) {\nentry:\n  ret i32 %a\n}\n")));
  ASSERT_OK_AND_ASSIGN(
      Module now,
      ParseModule(absl::StrCat(kDeclared,
                               "define i32 @f(i32 %a) {\nentry:\n"
                               "  %b = call i32 @outside(i32 %a, i32 %a)\n"
                               "  ret i32 %b\n}\n")));
  ASSERT_OK_AND_ASSIGN(Spec spec, ParseSpec("entry f"));
  UnsureSolver solver;
  ASSERT_OK_AND_ASSIGN(Report report,
                       Compare(before, now, spec, solver, {.threads = 1}));
  EXPECT_THAT(FailuresOf(report), Not(IsEmpty()));
  EXPECT_EQ(solver.long_questions, 0);
}

TEST(CheckTest, WhatIsNeverDoneMayDiffer) {
  for (std::string_view before : {kCallNever, kLoopNever}) {
    for (std::string_view now : {kCallNever, kOtherCallNever, kLoopNever}) {
      SCOPED_TRACE(absl::StrCat(before, now));
      ASSERT_OK_AND_ASSIGN(Report report,
                           CompareTexts(Never(before), Never(now), "entry f"));
      EXPECT_THAT(FailuresOf(report), IsEmpty());
    }
  }
}

// Two halves of one program.
std::string Both(std::string_view first, std::string_view second) {
  return absl::StrCat(first, second);
}

TEST(CheckTest, ALoopMayBeInAnotherDepthOfCalls) {
  std::string before = Both(kLoops, kCallsLoop);
  std::string now = Both(kLoops, kCallsThrough);
  constexpr std::string_view kSpec =
      "entry f\ninline loops\ninline through\ninline outside";
  ASSERT_OK_AND_ASSIGN(Report report, CompareTexts(before, now, kSpec));
  EXPECT_THAT(FailuresOf(report), IsEmpty());
  ASSERT_OK_AND_ASSIGN(report, CompareTexts(now, before, kSpec));
  EXPECT_THAT(FailuresOf(report), IsEmpty());
  // The old one has a loop of its own, too, which comes later.
  std::string own(
      Changed(Changed(kLoops, "@loops", "@f"), "i32 %n)", "i32 %n0)"));
  own = Changed(own, "entry:\n", "entry:\n  %n = call i32 @loops(i32 %n0)\n");
  std::string only(Changed(own, "call i32 @loops(i32 %n0)", "add i32 %n0, 0"));
  ASSERT_OK_AND_ASSIGN(
      report, CompareTexts(Both(kLoops, own), Both(kLoops, only), kSpec));
  EXPECT_THAT(FailuresOf(report), Not(IsEmpty()));
}

// A loop in a predicate whose end the predicate's argument decides.
constexpr std::string_view kPredicateThatCounts = R"(
define i32 @counts(i32 %n) {
entry:
  br label %loop
loop:
  %i = phi i32 [ 0, %entry ], [ %next, %loop ]
  %next = add i32 %i, 1
  %more = icmp ult i32 %next, %n
  br i1 %more, label %loop, label %out
out:
  ret i32 1
}
define i32 @f(i32 %n) {
entry:
  ret i32 %n
}
)";

// Each turn of such a loop is one more way that waits. The runner called itself
// for each, up to the million blocks of a predicate, for which no stack does,
// and what is known on the ways that wait takes more memory than there is. A
// function gives up after 1000 blocks, and the 1 MiB that redundant_tests gives
// a planted thread did not hold so many calls either. This program ended with
// SIGSEGV in both.
TEST(CheckTest, ALoopThatIsNotCountedFillsNeitherStackNorMemory) {
  ASSERT_OK_AND_ASSIGN(Report report,
                       CompareTexts(kPredicateThatCounts, kPredicateThatCounts,
                                    "entry f\nrequires f counts"));
  EXPECT_THAT(FailuresOf(report),
              Contains(HasSubstr("too many choices on one way")));

  pthread_attr_t usual = {};
  ASSERT_EQ(pthread_getattr_default_np(&usual), 0);
  pthread_attr_t small = usual;
  ASSERT_EQ(pthread_attr_setstacksize(&small, std::size_t{1} << 20), 0);
  ASSERT_EQ(pthread_setattr_default_np(&small), 0);
  absl::StatusOr<Report> unshared = CompareTexts(
      Changed(kLoops, "@loops", "@f"),
      "define i32 @f(i32 %n) {\nentry:\n  ret i32 %n\n}\n", "entry f");
  ASSERT_EQ(pthread_setattr_default_np(&usual), 0);
  ASSERT_TRUE(unshared.ok()) << unshared.status();
  EXPECT_THAT(FailuresOf(*unshared),
              Contains(HasSubstr("a loop that the versions do not share")));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Check, SameTest,
    testing::Values(
        Same{kKinds, kKinds, "entry f\ncase g 0 1\ncase g 0 3"},
        Same{Changed(kGivesProduct, "i64 %a, i64 8", "i64 3, i64 8"),
             Changed(kGivesProduct, "i64 %a, i64 8", "i64 3, i64 8"),
             "entry f\nallocator struct.z 0 0 1"},
        Same{Changed(kGivesProduct, "i64 %a, i64 8", "i64 0, i64 8"),
             Changed(kGivesProduct, "i64 %a, i64 8", "i64 0, i64 8"),
             "entry f\nallocator struct.z 0 0 1"},
        Same{Joined(kHeld, kEndsHeld), Joined(kHeld, kEndsHeld), kHeldSpec},
        Same{Changed(Joined(kHeld, kEndsHeld), "  br label %calls\ncalls:\n",
                     ""),
             Changed(Joined(kHeld, kEndsHeld), "  br label %calls\ncalls:\n",
                     ""),
             "entry f\ninline g\nfield struct.a 1"},
        // Set again in each turn of a loop.
        Same{
            Changed(Joined(kHeld, kEndsHeldLoop), "  br label %calls\ncalls:\n",
                    "  br label %calls\ncalls:\n"
                    "  %k = phi i32 [ 0, %entry ], [ %x, %calls ]\n"
                    "  %d = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
                    "  store i32 8, ptr %d\n"),
            Changed(Joined(kHeld, kEndsHeldLoop), "  br label %calls\ncalls:\n",
                    "  br label %calls\ncalls:\n"
                    "  %k = phi i32 [ 0, %entry ], [ %x, %calls ]\n"
                    "  %d = getelementptr %struct.a, ptr %p, i64 0, i32 1\n"
                    "  store i32 8, ptr %d\n"),
            "entry f\ninline g\nfield struct.a 1"},
        // It counts only with what is a number, and there.
        Same{kCounts, kCounts, "entry f\ncase f 0 1 each at area none"},
        // Without a name nobody uses the result.
        Same{"define void @f() {\nentry:\n"
             "  %c = call i32 @outside(i32 1, i32 1)\n  ret void\n}\n",
             "define void @f() {\nentry:\n"
             "  call i32 @outside(i32 1, i32 1)\n  ret void\n}\n"},
        Same{kUndefined, kOneCall}, Same{kUndefined, kProduct},
        Same{kNumbered, kNumbered}, Same{kTwoVariables, kOneVariable},
        Same{kVariable, kRegister}, Same{kRegister, kVariable},
        Same{kSums, kOtherSums, "entry f\nfield struct.a 0 5:6"},
        Same{kFollows, kFollows,
             "entry f\nholds f is_below two\nfollows f is_below_too two"},
        Same{kTwoCallers, Changed(kTwoCallers, "i32 0, 1", "i32 %n, 0"),
             "entry none\nentry some\ninline g\nholds g is_some one"},
        Same{kGSetsGuard, kGSetsGuard,
             "entry f\nfield struct.a 0\nfield struct.a 1 unless 0 7"},
        Same{kLargeVariables, kLargeVariables, "entry f\nfield struct.a 1"},
        Same{kFieldOfTwoWays, kFieldOfTwoWays, "entry f\nfield struct.a 1"},
        Same{kFieldIsRegister, kFieldIsRegister, "entry f\nfield struct.a 1"},
        Same{kCountsUnknown, kCountsUnknown, "entry f\ncase f 0 1 each at"},
        Same{kReadsGuarded, kReadsGuarded,
             "entry f\nfield struct.a 0\nfield struct.a 1 unless 0 7"},
        Same{kSetsGuard, kSetsGuard,
             "entry f\nfield struct.a 0\nfield struct.a 1 unless 0 7"},
        Same{kOne, kOne, "entry f\nnew_member struct.none 1"},
        Same{kKinds, kKinds, "entry g\nentry f\ninline g"},
        Same{kKinds, kKinds, "entry f\ninline g in f"}, Same{kUnset, kSetTwice},
        Same{kPredicatesOfCalls, kPredicatesOfCalls,
             "entry f\nrequires g is_one\nrequires f is_small"},
        Same{kStructs, kNoStructs, "entry g\nentry f\ninline g"},
        Same{kNotAlwaysSet, kNotAlwaysSet},
        // It may promise less.
        Same{Changed(kSays, "@f(ptr %p)", "@f(ptr noalias %p)"), kSays,
             "entry f\ninline g"},
        Same{kAllocates, kAllocates, "entry f\nallocator struct.z 0 1 2"},
        Same{kAllocates, kAllocates,
             "entry f\nallocator struct.z 0 1 2\nfield struct.z 1 extent 8"}));

// Two that run before `f`, and the second one's number.
std::string Constructed(std::string_view priority) {
  return absl::StrCat(R"(
@x = global i32 0
define void @sets() {
entry:
  store i32 1, ptr @x
  ret void
}
define void @unsets() {
entry:
  store i32 0, ptr @x
  ret void
}
define i32 @f() {
entry:
  %a = load i32, ptr @x
  ret i32 %a
}
@llvm.global_ctors = appending global [2 x { i32, ptr, ptr }] [{ i32, ptr, ptr } { i32 5, ptr @sets, ptr null }, { i32, ptr, ptr } { i32 )",
                      priority, ", ptr @unsets, ptr null }]\n");
}

TEST(CheckTest, WhatRunsBeforeTheEntriesIsTheSame) {
  std::string program = Constructed("6");
  ASSERT_OK_AND_ASSIGN(Report report,
                       CompareTexts(program, program, "entry f"));
  EXPECT_THAT(FailuresOf(report), IsEmpty());
  // They are compared, too.
  EXPECT_EQ(report.functions.size(), 3);
  std::string_view other = Changed(program, "store i32 0", "store i32 2");
  ASSERT_OK_AND_ASSIGN(report, CompareTexts(program, other, "entry f"));
  EXPECT_THAT(FailuresOf(report), Contains(HasSubstr("the memory differs")));
  // In another order.
  ASSERT_OK_AND_ASSIGN(report,
                       CompareTexts(program, Constructed("4"), "entry f"));
  EXPECT_THAT(FailuresOf(report),
              ElementsAre(HasSubstr("the versions have other constructors")));
}

// A program that is the same as itself, but not with such a specification.
struct Unproven {
  std::string_view program;
  std::string_view spec;
  std::string_view why;
};

class UnprovenTest : public testing::TestWithParam<Unproven> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(UnprovenTest, IsNotProven) {
  auto [program, spec, why] = GetParam();
  absl::StatusOr<Report> report = CompareTexts(program, program, spec);
  if (!report.ok()) {
    EXPECT_THAT(absl::StrCat(report.status()), HasSubstr(why));
    return;
  }
  EXPECT_THAT(FailuresOf(*report), Contains(HasSubstr(why)));
}

constexpr std::string_view kPredicates = R"(
define i32 @f(i32 %a) {
entry:
  ret i32 1
}
define i32 @of_other(i32 %b) {
entry:
  ret i32 1
}
define i32 @of_wide(i64 %a) {
entry:
  ret i32 1
}
define void @no_result(i32 %a) {
entry:
  ret void
}
define i32 @calls(i32 %a) {
entry:
  %c = call i32 @outside(i32 1, i32 1)
  ret i32 %c
}
)";
constexpr std::string_view kTable = R"(
@table = constant ptr @g
define i32 @g(i32 %a) {
entry:
  ret i32 1
}
define i32 @f(i32 %a) {
entry:
  %p = load ptr, ptr @table
  %c = call i32 %p(i32 %a)
  ret i32 %c
}
)";
constexpr std::string_view kFewArguments = R"(
define i32 @g(i32 %a, i32 %b) {
entry:
  ret i32 1
}
define i32 @f(i32 %a) {
entry:
  %c = call i32 @g(i32 %a)
  ret i32 %c
}
)";
constexpr std::string_view kClears = R"(
define void @f(ptr %a, ptr %b) {
entry:
  %a.addr = alloca ptr
  %b.addr = alloca ptr
  store ptr %a, ptr %a.addr
  store ptr %b, ptr %a.addr
  store ptr %b, ptr %b.addr
  %held = getelementptr %struct.a, ptr %b, i64 0, i32 1
  store i32 0, ptr %held
  ret void
}
)";

constexpr std::string_view kTakesNothing =
    "define i32 @f([0 x i32] %s) {\nentry:\n  ret i32 1\n}\n";
constexpr std::string_view kEscapes = R"(
declare void @take(ptr)
define i32 @f(ptr %a) {
entry:
  %a.addr = alloca ptr
  store ptr %a, ptr %a.addr
  call void @take(ptr %a.addr)
  ret i32 1
}
)";
constexpr std::string_view kVoidAllocator = R"(
%struct.z = type { ptr, ptr }
define i32 @f(ptr %z) {
entry:
  %member = getelementptr %struct.z, ptr %z, i64 0, i32 0
  %allocate = load ptr, ptr %member
  call void %allocate(ptr null, i32 1, i32 8)
  ret i32 1
}
)";
// `is_few` is about the second parameter of `g`, and its own first one.
constexpr std::string_view kPassesTen = R"(
define i32 @is_few(i32 %b, i32 %a) {
entry:
  %c = icmp ult i32 %b, 10
  %d = zext i1 %c to i32
  ret i32 %d
}
define i32 @is_other(i32 %none) {
entry:
  ret i32 1
}
define i32 @is_wide(i64 %b) {
entry:
  ret i32 1
}
define i32 @g(i32 %a, i32 %b) {
entry:
  ret i32 %b
}
define i32 @f(i32 %a) {
entry:
  %c = call i32 @g(i32 1, i32 %a)
  ret i32 %c
}
)";
// The size stands first.
constexpr std::string_view kGivesHundred = R"(
%struct.z = type { ptr, ptr }
define void @f(ptr %z) {
entry:
  %member = getelementptr %struct.z, ptr %z, i64 0, i32 0
  %allocate = load ptr, ptr %member
  %area = call ptr %allocate(i64 100)
  %second = getelementptr %struct.z, ptr %z, i64 0, i32 1
  store ptr %area, ptr %second
  ret void
}
)";
constexpr std::string_view kLoopsWithPredicate = R"(
define i32 @of_other(i32 %b) {
entry:
  ret i32 1
}
define i32 @f(i32 %a) {
entry:
  br label %loop
loop:
  %c = icmp eq i32 %a, 0
  br i1 %c, label %loop, label %out
out:
  ret i32 1
}
)";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Check, UnprovenTest,
    testing::Values(
        Unproven{kPredicates, "entry f\nrequires f none", "no predicate none"},
        Unproven{kPredicates, "entry f\nrequires f outside",
                 "no predicate outside"},
        Unproven{kPredicates, "entry f\nrequires f of_other",
                 "no b for of_other at f/entry"},
        Unproven{kPredicates, "entry f\nrequires f of_wide",
                 "a has another type in of_wide"},
        Unproven{kPredicates, "entry f\nrequires f no_result",
                 "no_result is no predicate"},
        Unproven{kPredicates, "entry f\nrequires f calls",
                 "calls is no predicate"},
        Unproven{kPredicates, "entry f\ncase f 1 0", "a case of no parameter"},
        Unproven{kTable, "entry f\ncase g 0 1",
                 "may be called through a pointer"},
        Unproven{kTable, "entry f\nrequires g g",
                 "may be called through a pointer"},
        Unproven{kPredicatesOfCalls, "entry f\nrequires g one_and_two",
                 "g is not called as the specification says"},
        Unproven{kPredicatesOfCalls, "entry f\nrequires g none",
                 "no predicate none"},
        // Where no proof stops, nothing would check these.
        Unproven{kFollows, "entry f\nholds f is_below entry",
                 "the proof never stops at entry, so nothing checks is_below "
                 "there"},
        Unproven{kFollows, "entry f\nfollows f is_below none",
                 "the proof never stops at none"},
        Unproven{kPredicates, "entry f\nholds f of_other entry",
                 "the proof never stops at entry"},
        Unproven{kFollows, "entry f\nholds none is_below two",
                 "the proof never stops at two"},
        Unproven{kReadNoMore, "entry f\ninline g\nholds g is_some two",
                 "g/two: it has no value there that is read"},
        Unproven{kTwoCallers, "entry never\ninline g\nholds g is_some one",
                 "the proof never stops at one"},
        Unproven{kField, "entry f\nholds f of_other two",
                 "no predicate of_other"},
        Unproven{kTakesNothing, "entry f", "another type of a parameter"},
        Unproven{kEscapes,
                 "entry f\nfield struct.a 1\ndiffers f struct.a 1 same_in 0",
                 "the parameter a.addr changes"},
        Unproven{kVoidAllocator, "entry f\nallocator struct.z 0 1 2",
                 "an allocator without a result"},
        Unproven{kAllocates,
                 "entry f\nallocator struct.z 0 1 2\nfield struct.z 1 extent 7",
                 "struct.z.1 may point to more"},
        Unproven{kPassesTen, "entry f\nrequires g is_few",
                 "g is not called as the specification says"},
        Unproven{kPassesTen, "entry f\nrequires g is_other",
                 "no none for is_other"},
        Unproven{kPassesTen, "entry f\nrequires g is_wide",
                 "b has another type in is_wide"},
        Unproven{kGivesHundred,
                 "entry f\nallocator struct.z 0 0\n"
                 "field struct.z 1 extent 10",
                 "struct.z.1 may point to more"},
        Unproven{kGivesHundred, "entry f\nallocator struct.z 0 1",
                 "an allocator without its size"},
        Unproven{kGivesProduct, "entry f\nallocator struct.z 0 0 1",
                 "an allocator whose size may wrap"},
        Unproven{Changed(kGivesProduct, "i64 %a, i64 8",
                         "i64 4294967296, i64 4294967296"),
                 "entry f\nallocator struct.z 0 0 1",
                 "an allocator whose size may wrap"},
        Unproven{Joined(kHeld, "store i32 9, ptr %c\n  ret i32 1\n}\n"),
                 kHeldSpec, "the address of a field goes further"},
        Unproven{kOne, "entry f\nentry none", "no function none"},
        Unproven{kLoopsWithPredicate, "entry f\nholds f of_other loop",
                 "no b for of_other at f/loop"},
        Unproven{kOne, "entry f\nfield struct.none 0",
                 "no member 0 of struct.none"},
        Unproven{kFewArguments, "entry f\ncase g 1 1",
                 "g is not called as the specification says"},
        Unproven{kKinds, "entry f\ncase g 0 1",
                 "g is not called as the specification says"},
        Unproven{kClears,
                 "entry f\nfield struct.a 1\ndiffers f struct.a 1 same_in 9",
                 "same_in no parameter"},
        Unproven{kClears,
                 "entry f\nfield struct.a 1\ndiffers f struct.a 1 same_in 0",
                 "the parameter a.addr changes"},
        Unproven{kClears,
                 "entry f\nfield struct.a 1\n"
                 "differs f struct.a 1 same_in 1 unless 5",
                 "f has no result"},
        Unproven{kSetsFive,
                 "entry f\nfield struct.a 1\ndiffers f struct.a 1 same_in 0",
                 "the parameter a.addr changes"}));

TEST(CheckTest, AnArrayOfAStructThatGrewIsNotKnown) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      CompareTexts(kArray, kArrayOfLarger, "entry f\nnew_member struct.g 1"));
  EXPECT_THAT(FailuresOf(report),
              Contains(HasSubstr("an array of a struct that grew")));
}

// Twice as many bytes are not the whole of a struct that grew, unless the old
// version shows that there is one.
TEST(CheckTest, OnlyAStructThatIsThereGrew) {
  auto same = [](std::string_view before_copy, bool is_same) {
    SCOPED_TRACE(before_copy);
    auto with = [&](std::string_view text) {
      return absl::StrCat(
          "%struct.a = type { i64, i64 }\n%struct.old = type { i64 }\n"
          "%struct.h = type { i64, i64 }\n",
          absl::StrReplaceAll(
              text, {{"entry:\n", absl::StrCat("entry:\n", before_copy)}}));
    };
    std::string now = absl::StrReplaceAll(
        with(kLarge), {{"%struct.old = type { i64 }\n", ""},
                       {"%struct.old", "%struct.a"},
                       {"%struct.h = type { i64, i64 }",
                        "%struct.h = type { i64, i64, i64 }"}});
    ASSERT_OK_AND_ASSIGN(
        Report report,
        CompareTexts(with(kSmall), now,
                     "entry f\nnew_member struct.g 1\nnew_member struct.h "
                     "2\nallocator struct.g 0 0"));
    if (is_same) {
      EXPECT_THAT(FailuresOf(report), IsEmpty());
    } else {
      EXPECT_THAT(FailuresOf(report),
                  Contains(HasSubstr("the memory differs")));
    }
  };
  constexpr std::string_view kTo =
      "  %a = getelementptr inbounds %struct.g, ptr %to, i64 0, i32 0\n";
  constexpr std::string_view kFrom =
      "  %b = getelementptr inbounds %struct.g, ptr %from, i64 0, i32 0\n";
  same("", false);
  same(kTo, false);
  same(kFrom, false);
  same(absl::StrCat(kTo, kFrom), true);
  // Others are there.
  same("  %a = getelementptr inbounds %struct.a, ptr %to, i64 0, i32 0\n",
       false);
  same("  %a = getelementptr inbounds %struct.h, ptr %to, i64 0, i32 0\n",
       false);
  same("  %a = getelementptr inbounds %struct.old, ptr %to, i64 0, i32 0\n",
       false);
}

// So does an allocator that is asked for as much.
TEST(CheckTest, WhatIsAllocatedForAStructIsOne) {
  constexpr std::string_view kText = R"(
%struct.g = type { ptr }
declare void @llvm.memset.p0.i64(ptr, i8, i64, i1)
define ptr @f(ptr %z, ptr %p) {
entry:
  %member = getelementptr %struct.g, ptr %z, i64 0, i32 0
  %allocate = load ptr, ptr %member
  %area = call ptr %allocate(i64 8)
  %c = icmp eq ptr %area, null
  br i1 %c, label %none, label %some
some:
  call void @llvm.memset.p0.i64(ptr %area, i8 0, i64 8, i1 false)
  ret ptr %area
none:
  ret ptr null
}
)";
  constexpr std::string_view kSpec =
      "entry f\nnew_member struct.g 1\nallocator struct.g 0 0";
  auto grown = [](std::string_view text) {
    return absl::StrReplaceAll(
        text, {{"{ ptr }", "{ ptr, ptr }"}, {"i64 8", "i64 16"}});
  };
  ASSERT_OK_AND_ASSIGN(Report report, CompareTexts(kText, grown(kText), kSpec));
  EXPECT_THAT(FailuresOf(report), IsEmpty());
  EXPECT_THAT(report.differences,
              Contains("an allocator may be asked for 16 bytes where it was "
                       "asked for 8, as struct.g has grown"));
  // So many of the larger struct are too many.
  std::string many = absl::StrReplaceAll(
      kText,
      {{"%allocate(i64 8)", "%allocate(i64 1152921504606846976, i64 8)"}});
  ASSERT_OK_AND_ASSIGN(
      report,
      CompareTexts(many, grown(many),
                   "entry f\nnew_member struct.g 1\nallocator struct.g 0 0 1"));
  EXPECT_THAT(FailuresOf(report),
              Contains(HasSubstr("an allocator whose size may wrap")));
  // The new version forgot that the struct is larger now.
  ASSERT_OK_AND_ASSIGN(
      report,
      CompareTexts(kText,
                   absl::StrReplaceAll(grown(kText), {{"%allocate(i64 16)",
                                                       "%allocate(i64 8)"}}),
                   kSpec));
  EXPECT_THAT(FailuresOf(report),
              Contains(HasSubstr("as many as a struct had that has grown")));
  std::string other =
      absl::StrReplaceAll(kText, {{"(ptr %area, i8", "(ptr %p, i8"}});
  ASSERT_OK_AND_ASSIGN(report, CompareTexts(other, grown(other), kSpec));
  EXPECT_THAT(FailuresOf(report), Contains(HasSubstr("the memory differs")));
  // It was asked for more than the struct.
  other =
      absl::StrReplaceAll(kText, {{"%allocate(i64 8)", "%allocate(i64 32)"}});
  ASSERT_OK_AND_ASSIGN(report, CompareTexts(other, grown(other), kSpec));
  EXPECT_THAT(FailuresOf(report), Contains(HasSubstr("a fill of")));
}

// There, what is allocated for one need not grow.
TEST(CheckTest, AStructMayHaveRoomForANewMember) {
  constexpr std::string_view kText = R"(
%struct.g = type { ptr, i32 }
define i32 @f(ptr %z) {
entry:
  %member = getelementptr %struct.g, ptr %z, i64 0, i32 0
  %allocate = load ptr, ptr %member
  %area = call ptr %allocate(i64 16)
  ret i32 1
}
)";
  ASSERT_OK_AND_ASSIGN(
      Report report,
      CompareTexts(kText, absl::StrReplaceAll(kText, {{"i32 }", "i32, i32 }"}}),
                   "entry f\nnew_member struct.g 2\nnew_member struct.none 1\n"
                   "allocator struct.g 0 0"));
  EXPECT_THAT(FailuresOf(report), IsEmpty());
  EXPECT_THAT(report.differences, Contains("member 2 of struct.g is new"));
  EXPECT_THAT(report.differences,
              Not(Contains(HasSubstr("an allocator may be asked"))));
  EXPECT_THAT(report.pairs(), ElementsAre("allocator struct.g member 0",
                                          "new_member struct.g member 2",
                                          "new_member struct.none member 1"));
}

TEST(CheckTest, AnEntryMayBeMissingInOneVersion) {
  ASSERT_OK_AND_ASSIGN(Report report, CompareTexts("", kOne, "entry f"));
  EXPECT_THAT(FailuresOf(report), Contains("only one version has it"));
}

// Where ways meet, a field that differs in one struct may differ in all others.
TEST(CheckTest, AFieldThatDiffersOnTheWayIsNotKnownAtTheEnd) {
  std::string now =
      absl::StrReplaceAll(kField, {{"store i32 1,", "store i32 2,"}});
  constexpr std::string_view kSpec = "entry f\nfield struct.a 1";
  ASSERT_OK_AND_ASSIGN(Report same, CompareTexts(kField, kField, kSpec));
  EXPECT_THAT(FailuresOf(same), IsEmpty());
  ASSERT_OK_AND_ASSIGN(Report report, CompareTexts(kField, now, kSpec));
  EXPECT_THAT(FailuresOf(report),
              Contains(HasSubstr("struct.a.1 differs at the end")));
}

// Of two blocks of memory only the size of the last is known.
TEST(CheckTest, ACallMayFreeWhatWasAllocated) {
  std::string first = absl::StrReplaceAll(
      kAllocates, {{"store ptr %second,", "store ptr %first,"}});
  ASSERT_OK_AND_ASSIGN(
      Report report,
      CompareTexts(
          first, first,
          "entry f\nallocator struct.z 0 1 2\nfield struct.z 1 extent 8"));
  EXPECT_THAT(FailuresOf(report),
              Contains(HasSubstr("struct.z.1 may point to more")));
}

// A function that others gave may use a field, unless it is a releaser.
TEST(CheckTest, AReleaserUsesNoField) {
  constexpr std::string_view kText = R"(
%struct.z = type { ptr, i32 }
@pointer = constant ptr @g
define void @g(ptr %z) {
entry:
  %a = getelementptr %struct.z, ptr %z, i64 0, i32 1
  %b = load i32, ptr %a
  store i32 %b, ptr %z
  ret void
}
define void @f(ptr %z) {
entry:
  %a = getelementptr %struct.z, ptr %z, i64 0, i32 1
  store i32 1, ptr %a
  %member = getelementptr %struct.z, ptr %z, i64 0, i32 0
  %release = load ptr, ptr %member
  call void %release(ptr %z)
  ret void
}
)";
  std::string other =
      absl::StrReplaceAll(kText, {{"i32 1, ptr", "i32 2, ptr"}});
  constexpr std::string_view kSpec =
      "entry f\nfield struct.z 1\ndiffers f struct.z 1";
  ASSERT_OK_AND_ASSIGN(Report report, CompareTexts(kText, other, kSpec));
  EXPECT_THAT(FailuresOf(report),
              Contains(HasSubstr("struct.z.1 differs at a call of")));
  ASSERT_OK_AND_ASSIGN(
      report,
      CompareTexts(kText, other, absl::StrCat(kSpec, "\nreleaser struct.z 0")));
  EXPECT_THAT(FailuresOf(report), IsEmpty());
  EXPECT_THAT(report.pairs(), Contains("releaser struct.z member 0"));
}

// It says how large the struct is, but not which one it is.
TEST(CheckTest, AReferenceToAStructThatGrewSaysMore) {
  constexpr std::string_view kText = R"(
%struct.g = type { i32, i32 }
define void @f(ptr nonnull dereferenceable(8) %p) {
entry:
  ret void
}
)";
  ASSERT_OK_AND_ASSIGN(
      Report report,
      CompareTexts(kText,
                   absl::StrReplaceAll(
                       kText, {{"i32 }", "i32, i32 }"}, {"(8)", "(12)"}}),
                   "entry f\nnew_member struct.g 2"));
  EXPECT_THAT(FailuresOf(report),
              Contains(HasSubstr("another type of a parameter")));
}

TEST(CheckTest, AReleaserIsNoOtherFunction) {
  ASSERT_OK_AND_ASSIGN(Report report,
                       CompareTexts(kFirstMember, kSecondMember,
                                    "entry f\nreleaser struct.z 0"));
  EXPECT_THAT(FailuresOf(report),
              Contains(HasSubstr("the old one calls a pointer")));
}

TEST(CheckTest, NothingIsNoProof) {
  ASSERT_OK_AND_ASSIGN(Report report, CompareTexts(kOne, kOne, ""));
  EXPECT_FALSE(report.same());
}

}  // namespace
}  // namespace bedrock
