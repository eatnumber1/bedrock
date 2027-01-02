// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a proof knows of a right that exists once, such as to free a block.
//
// No proof was tried, for the reasons in equivalence_test.cc.
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_replace.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/property.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/status.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsSupersetOf;
using ::testing::Matcher;
using ::testing::Not;
using ::testing::Pair;
using ::testing::SizeIs;

// What is outside, and the predicates.
constexpr std::string_view kProgram = R"ll(
%struct.two = type { i64, i64 }
@.str = private unnamed_addr constant [5 x i8] c"free\00", align 1
@.str.1 = private unnamed_addr constant [4 x i8] c"end\00", align 1
@changed = global [5 x i8] c"free\00", align 1
@elsewhere = external constant [5 x i8], align 1
@.str.2 = private unnamed_addr constant [4 x i8] c"odd\00", align 1
@.str.3 = private unnamed_addr constant [6 x i8] c"close\00", align 1
declare ptr @make()
declare i64 @number()
declare void @begin(ptr)
declare void @begin_both(ptr, ptr)
declare void @put(ptr)
declare void @put_number(i64)
declare void @put_both(ptr, ptr)
declare void @stop(ptr)
declare void @look(ptr %given)
declare ptr @again(ptr)
declare ptr @renew(ptr)
declare void @remake(ptr)
declare i32 @open_one()
declare i32 @open_same(i32)
declare void @close_one(i32)
declare void @close_any(i32)
declare void @read_one(i32)
declare i32 @give_one(i32 %given)
declare i32 @send(ptr %given)
declare i32 @send_any(ptr %given)
declare i32 @send_both(ptr %given, ptr %other)
declare i32 @swap(ptr %given, ptr %other)
declare void @fill(ptr %given)
define zeroext i1 @failed(ptr %given, i32 %result) {
entry:
  %is = icmp ne i32 %result, 0
  ret i1 %is
}
define zeroext i1 @was_kept(i32 %given, i32 %result) {
entry:
  %is = icmp ne i32 %result, 0
  ret i1 %is
}
define zeroext i1 @failed_on_two_ways(ptr %given, i32 %result) {
entry:
  %is_less = icmp slt i32 %result, 0
  br i1 %is_less, label %less, label %more
less:
  ret i1 true
more:
  %is = icmp ne i32 %result, 0
  ret i1 %is
}
define zeroext i1 @both_failed(ptr %given, ptr %other, i32 %result) {
entry:
  %is = icmp ne i32 %result, 0
  ret i1 %is
}
declare i128 @wide(i128, i64)
declare double @real(double)
declare {i64, i64} @both_of(ptr byval(%struct.two) align 8, {i64, i64})
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
declare zeroext i1 @bedrock_has_right(ptr, ptr)
define zeroext i1 @has_p(ptr %kept) {
entry:
  %has = call zeroext i1 @bedrock_has_right(ptr @.str, ptr %kept)
  ret i1 %has
}
define zeroext i1 @has_d(i32 %held) {
entry:
  %wide = zext i32 %held to i64
  %place = inttoptr i64 %wide to ptr
  %has = call zeroext i1 @bedrock_has_right(ptr @.str.3, ptr %place)
  ret i1 %has
}
define zeroext i1 @has_end(ptr %kept) {
entry:
  %has = call zeroext i1 @bedrock_has_right(ptr @.str.1, ptr %kept)
  ret i1 %has
}
define zeroext i1 @x_has_it(ptr %x) {
entry:
  %has = call zeroext i1 @bedrock_has_right(ptr @.str, ptr %x)
  ret i1 %has
}
define zeroext i1 @given_has_it(ptr %given) {
entry:
  %has = call zeroext i1 @bedrock_has_right(ptr @.str, ptr %given)
  ret i1 %has
}
define zeroext i1 @odd_is_had(ptr %given) {
entry:
  %has = call zeroext i1 @bedrock_has_right(ptr @.str.2, ptr %given)
  ret i1 %has
}
define zeroext i1 @unnamed_is_had(ptr %given) {
entry:
  %has = call zeroext i1 @bedrock_has_right(ptr %given, ptr %given)
  ret i1 %has
}
define zeroext i1 @part_is_had(ptr %given) {
entry:
  %name = getelementptr i8, ptr @.str, i64 1
  %has = call zeroext i1 @bedrock_has_right(ptr %name, ptr %given)
  ret i1 %has
}
define zeroext i1 @changed_is_had(ptr %given) {
entry:
  %has = call zeroext i1 @bedrock_has_right(ptr @changed, ptr %given)
  ret i1 %has
}
define zeroext i1 @elsewhere_is_had(ptr %given) {
entry:
  %has = call zeroext i1 @bedrock_has_right(ptr @elsewhere, ptr %given)
  ret i1 %has
}
define zeroext i1 @asks_p(ptr %kept) {
entry:
  %has = call zeroext i1 @bedrock_has_right(ptr @.str, ptr %kept)
  ret i1 true
}
define zeroext i1 @asks_end_of_p(ptr %kept) {
entry:
  %has = call zeroext i1 @bedrock_has_right(ptr @.str.1, ptr %kept)
  ret i1 true
}
define zeroext i1 @has_p_as_b(ptr %kept, i1 %b) {
entry:
  %has = call zeroext i1 @bedrock_has_right(ptr @.str, ptr %kept)
  %is_so = icmp eq i1 %has, %b
  ret i1 %is_so
}
define zeroext i1 @has_p_if_b(ptr %kept, i1 %b) {
entry:
  br i1 %b, label %ask, label %end
ask:
  %has = call zeroext i1 @bedrock_has_right(ptr @.str, ptr %kept)
  ret i1 %has
end:
  ret i1 true
}
@state = global i32 0, align 4
declare void @try_put(ptr %given)
define zeroext i1 @is_idle(ptr %given) {
entry:
  %now = load i32, ptr @state, align 4
  %is = icmp eq i32 %now, 0
  ret i1 %is
}
define void @quiet(ptr %given) {
entry:
  ret void
}
define void @looks(ptr %given) {
entry:
  call void @look(ptr %given)
  ret void
}
define void @tells(ptr %given) {
entry:
  call void @put(ptr %given)
  ret void
}
define void @points(ptr %put) {
entry:
  call void %put(ptr null)
  ret void
}
define void @through(ptr %given) {
entry:
  %to = alloca ptr, align 8
  store ptr @put, ptr %to, align 8
  %call = load ptr, ptr %to, align 8
  call void %call(ptr %given)
  ret void
}
define void @reads(ptr %given) {
entry:
  call void @fill(ptr %given)
  ret void
}
define void @hands_on(ptr %given) {
entry:
  call void @tells(ptr %given)
  call void @tells(ptr null)
  ret void
}
define zeroext i1 @is_odd(i32 %given) {
entry:
  ret i1 true
}
define zeroext i1 @is_p(ptr %given, ptr %kept) {
entry:
  %is_p = icmp eq ptr %given, %kept
  %is_any = icmp ne ptr %given, null
  %both = and i1 %is_p, %is_any
  ret i1 %both
}
)ll";

// What is said of a function that is outside.
struct Outside {
  std::string_view name;
  std::string_view lines;
};
constexpr Outside kOutside[] = {
    {.name = "make", .lines = "makes free make\ntakes_none make end"},
    {.name = "number", .lines = "makes free number"},
    {.name = "begin", .lines = "makes end begin 0"},
    {.name = "begin_both",
     .lines = "makes end begin_both 0\nmakes end begin_both 1"},
    {.name = "put", .lines = "uses free put 0 or_none\ntakes_none put end"},
    {.name = "put_number", .lines = "uses free put_number 0"},
    {.name = "put_both", .lines = "uses free put_both 0 1"},
    {.name = "stop", .lines = "uses end stop 0\ntakes_none stop free"},
    {.name = "look", .lines = ""},
    {.name = "send", .lines = "passes free send 0 unless failed"},
    {.name = "send_any",
     .lines = "passes free send_any 0 or_none unless failed_on_two_ways"},
    {.name = "send_both",
     .lines = "passes free send_both 0 unless both_failed\n"
              "passes free send_both 1 unless both_failed"},
    {.name = "swap",
     .lines = "passes free swap 0 unless both_failed\nmakes free swap 1"},
    {.name = "fill", .lines = "needs free fill 0"},
    {.name = "remake", .lines = "uses free remake 0\nmakes free remake 0"},
    {.name = "open_one", .lines = "makes close open_one"},
    {.name = "open_same", .lines = "makes close open_same 0"},
    {.name = "close_one", .lines = "uses close close_one 0"},
    {.name = "close_any", .lines = "uses close close_any 0 or_none"},
    {.name = "read_one", .lines = "needs close read_one 0"},
    {.name = "give_one", .lines = "passes close give_one 0 unless was_kept"},
    {.name = "again", .lines = "uses free again 0 or_none\nmakes free again"}};

// Answers `left` questions and no more.
class FailingSolver : public Solver {
 public:
  explicit FailingSolver(int left) : Solver(Z3_PATH), left_(left) {}
  absl::StatusOr<Answer> Ask(const std::string &question,
                             Effort effort) override {
    has_refused_ = left_ == 0;
    if (has_refused_) return InternalErrorBuilder() << "no solver";
    --left_;
    return Solver::Ask(question, effort);
  }
  bool has_refused() const { return has_refused_; }

 private:
  int left_;
  bool has_refused_ = false;
};

struct Code {
  std::string_view name;
  std::string_view body;
  // What the failure says, or nothing if it is proven.
  std::string_view why = {};
  std::string_view spec = {};  // more of it
  std::string_view must = {};  // of both rights
};

absl::StatusOr<Report> ProveWith(Solver &solver, const Code &code) {
  std::string spec = absl::StrCat("true f\nright free ", code.must,
                                  "\nright end ", code.must, "\n");
  if (absl::StrContains(code.body, "(i32 ")) {
    absl::StrAppend(&spec, "right close ", code.must, " none i32 -1\n");
  }
  for (const Outside &outside : kOutside) {
    if (!absl::StrContains(code.body, absl::StrCat("@", outside.name, "("))) {
      continue;
    }
    absl::StrAppend(&spec, "trusted ", outside.name, "\n", outside.lines, "\n");
  }
  absl::StrAppend(&spec, code.spec);
  ASSIGN_OR_RETURN(Spec parsed,
                   ParseSpec(spec, std::nullopt, SpecWriter::kGuarantees));
  // A predicate may name a variable of the source, and no number that the
  // compiler made.
  std::string body = absl::StrReplaceAll(
      code.body,
      {{"%p = call ptr @make()\n",
        "%p = call ptr @make()\n  store ptr %p, ptr %kept, align 8\n"},
       {"%d = call i32 @open_one()\n",
        "%d = call i32 @open_one()\n"
        "  store i32 %d, ptr %held, align 4\n"}});
  return Prove(absl::StrCat(kProgram,
                            "define i1 @f(ptr %x, i64 %n, i1 %b) {\nentry:\n"
                            "  %kept = alloca ptr, align 8\n"
                            "  store ptr %x, ptr %kept, align 8\n"
                            "  %held = alloca i32, align 4\n"
                            "  store i32 -1, ptr %held, align 4\n",
                            body, "  ret i1 true\n}\n"),
               parsed, solver, {});
}

absl::StatusOr<Report> ProveCode(const Code &code) {
  Solver solver(Z3_PATH);
  return ProveWith(solver, code);
}

std::string FailuresOf(const Report &report) {
  std::string failures;
  for (const FunctionReport &function : report.functions) {
    absl::StrAppend(&failures, absl::StrJoin(function.failures, "\n"), "\n");
  }
  return failures;
}

// That the failures have `why`, or that there are none if it is empty.
Matcher<std::string> FailsAs(std::string_view why) {
  if (why.empty()) return Not(HasSubstr(":"));
  return HasSubstr(why);
}

class RightsTest : public testing::TestWithParam<Code> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RightsTest, IsUsedOnce) {
  ASSERT_OK_AND_ASSIGN(Report report, ProveCode(GetParam()));
  ASSERT_THAT(report.functions, Not(SizeIs(0)));
  std::string failures = FailuresOf(report);
  EXPECT_THAT(failures, Not(HasSubstr("no answer")));
  EXPECT_THAT(failures, FailsAs(GetParam().why));
}

constexpr std::string_view kNotHad =
    "put uses the right free of its parameter 0, which may not have it";
constexpr std::string_view kMayTake = "look may take the right free";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Straight, RightsTest,
    testing::Values(
        Code{"MadeAndPut",
             "  %p = call ptr @make()\n  call void @put(ptr %p)\n"},
        Code{"PutOfNull", "  call void @put(ptr null)\n"},
        Code{"PutTwice",
             "  %p = call ptr @make()\n  call void @put(ptr %p)\n"
             "  call void @put(ptr %p)\n",
             kNotHad},
        Code{"PutByAnotherName",
             "  %p = call ptr @make()\n"
             "  %q = getelementptr i8, ptr %p, i64 %n\n"
             "  call void @put(ptr %p)\n  call void @put(ptr %q)\n",
             kNotHad},
        Code{"TwoMade",
             "  %p = call ptr @make()\n  %q = call ptr @make()\n"
             "  call void @put(ptr %p)\n  call void @put(ptr %q)\n"},
        Code{"PutIfEqual",
             "  %p = call ptr @make()\n  %q = call ptr @make()\n"
             "  call void @put(ptr %p)\n  %same = icmp eq ptr %p, %q\n"
             "  br i1 %same, label %end, label %other\n"
             "other:\n  call void @put(ptr %q)\n  br label %end\nend:\n"},
        Code{"PutOnOneWay",
             "  %p = call ptr @make()\n  br i1 %b, label %one, label %end\n"
             "one:\n  call void @put(ptr %p)\n  br label %end\n"
             "end:\n  call void @put(ptr %p)\n",
             kNotHad},
        Code{"OfTheCaller", "  call void @put(ptr %x)\n", kNotHad},
        Code{"OfTheCallerWhoHasIt", "  call void @put(ptr %x)\n", "",
             "requires f x_has_it\n"},
        Code{"OfTheCallerWhoHasItTwice",
             "  call void @put(ptr %x)\n  call void @put(ptr %x)\n", kNotHad,
             "requires f x_has_it\n"},
        Code{"OfTheCallerWhoHasAnother", "  call void @stop(ptr %x)\n",
             "stop uses the right end of its parameter 0",
             "requires f x_has_it\n"},
        Code{"OfTheCallerAndNoLine", "  call void @look(ptr %x)\n", kMayTake,
             "requires f x_has_it\ntakes_none look end\n"},
        Code{"OfTheCallerAndNoLineOfAnother", "  call void @look(ptr %x)\n", "",
             "requires f x_has_it\ntakes_none look free\n"},
        Code{"OfMemory",
             "  %p = load ptr, ptr %x, align 8\n  call void @put(ptr %p)\n",
             kNotHad},
        Code{"ByACopy",
             "  %from = alloca ptr, align 8\n  %to = alloca ptr, align 8\n"
             "  %p = call ptr @make()\n  store ptr %p, ptr %from, align 8\n"
             "  call void @llvm.memcpy.p0.p0.i64(ptr align 8 %to, ptr align 8 "
             "%from, i64 8, i1 false)\n"
             "  %q = load ptr, ptr %to, align 8\n"
             "  call void @put(ptr %p)\n  call void @put(ptr %q)\n",
             kNotHad},
        Code{"OfANumber",
             "  %p = call i64 @number()\n  %any = icmp ne i64 %p, 0\n"
             "  br i1 %any, label %use, label %end\n"
             "use:\n  call void @put_number(i64 %p)\n  br label %end\nend:\n"},
        // Only `or_none` lets a null pass.
        Code{"OfANumberThatMayBeNull",
             "  %p = call i64 @number()\n  call void @put_number(i64 %p)\n",
             "put_number uses the right free of its parameter 0"},
        Code{"OfAParameter",
             "  %v = alloca i64, align 8\n  call void @begin(ptr %v)\n  call "
             "void @stop(ptr %v)\n"},
        Code{"OfAParameterThatMayBeNull",
             "  call void @begin(ptr %x)\n  call void @stop(ptr %x)\n",
             "stop uses the right end of its parameter 0"},
        Code{"OfAParameterTwice",
             "  %v = alloca i64, align 8\n  call void @begin(ptr %v)\n  call "
             "void @stop(ptr %v)\n"
             "  call void @stop(ptr %v)\n",
             "stop uses the right end of its parameter 0"},
        // A null has no right, also where it is given one.
        Code{"OfANullParameter",
             "  call void @begin(ptr null)\n  call void @stop(ptr null)\n",
             "stop uses the right end of its parameter 0"},
        Code{"OfAnotherKind",
             "  %p = call ptr @make()\n  call void @stop(ptr %p)\n",
             "stop uses the right end of its parameter 0"}),
    CaseName());

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Calls, RightsTest,
    testing::Values(
        Code{"BothParameters",
             "  %p = call ptr @make()\n  %q = call ptr @make()\n"
             "  %no_p = icmp eq ptr %p, null\n  %no_q = icmp eq ptr %q, null\n"
             "  %no = or i1 %no_p, %no_q\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  call void @put_both(ptr %p, ptr %q)\n"
             "  br label %end\nend:\n"},
        Code{"OneAsBothParameters",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  call void @put_both(ptr %p, ptr %p)\n"
             "  br label %end\nend:\n",
             "put_both uses the right free of its parameter 1"},
        Code{"UsedAndMade",
             "  %p = call ptr @make()\n  %q = call ptr @again(ptr %p)\n"
             "  call void @put(ptr %q)\n"},
        Code{"UsedAndMadeAndUsed",
             "  %p = call ptr @make()\n  %q = call ptr @again(ptr %p)\n"
             "  call void @put(ptr %p)\n",
             kNotHad},
        // The line of each: what it has is used, and then it is given another.
        Code{"UsedAndMadeOfAParameter",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  call void @remake(ptr %p)\n  call void @put(ptr %p)\n"
             "  br label %end\nend:\n"},
        Code{"NoLine",
             "  %p = call ptr @make()\n  call void @look(ptr %p)\n"
             "  call void @put(ptr %p)\n",
             kMayTake},
        // It is given another address, but may have this one.
        Code{"NoLineOfAnother",
             "  %p = call ptr @make()\n  call void @look(ptr %x)\n", kMayTake},
        Code{"NoLineOfAPointer",
             "  %p = call ptr @make()\n  call void %x(ptr %p)\n",
             "a pointer may take the right free"},
        Code{"NoLineOfAssembly",
             "  %p = call ptr @make()\n"
             "  call void asm sideeffect \"nop\", \"r\"(ptr %p)\n",
             "may take the right free"},
        Code{"NoLineAndNothingHeld",
             "  call void @look(ptr %x)\n  %p = call ptr @make()\n"
             "  call void @put(ptr %p)\n  call void @look(ptr %x)\n"},
        Code{"TakesNone",
             "  %p = call ptr @make()\n  call void @look(ptr %p)\n"
             "  call void @put(ptr %p)\n",
             "", "takes_none look free\n"},
        Code{"TakesNoneOfAnotherKind",
             "  %p = call ptr @make()\n  call void @look(ptr %p)\n", kMayTake,
             "takes_none look end\n"},
        // What is trusted of it says that it is what is already held.
        Code{"MadeWhileHeld",
             "  %p = call ptr @make()\n  %q = call ptr @make()\n",
             "can't all be true", "trusted make is_p\n"},
        Code{"RequiredAndHad",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  call void @look(ptr %p)\n  call void @put(ptr %p)\n"
             "  br label %end\nend:\n",
             "", "takes_none look free\nrequires look given_has_it\n"},
        Code{"RequiredAndNotHad",
             "  %p = call ptr @make()\n  call void @put(ptr %p)\n"
             "  call void @look(ptr %p)\n",
             "look is not called as the specification says",
             "takes_none look free\nrequires look given_has_it\n"}),
    CaseName());

// A loop that does nothing, and what is done in it or after it.
constexpr std::string_view kPutAfterALoop =
    "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
    "  br i1 %no, label %end, label %loop\n"
    "loop:\n  br i1 %b, label %loop, label %after\n"
    "after:\n  call void @put(ptr %p)\n  br label %end\nend:\n";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Places, RightsTest,
    testing::Values(
        Code{"PutAfterALoop", kPutAfterALoop, "", "holds f has_p loop\n"},
        Code{"PutAfterALoopThatSaysNothing", kPutAfterALoop, kNotHad},
        // What `holds` says has a right is no null, which would get none back.
        Code{"SentInEachTurnUntilThatWorks",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %loop\n"
             "loop:\n  %e = call i32 @send(ptr %p)\n"
             "  %bad = icmp ne i32 %e, 0\n"
             "  br i1 %bad, label %loop, label %end\nend:\n",
             "", "holds f has_p loop\ntakes_none send end\n"},
        Code{"PutInALoop",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %loop\n"
             "loop:\n  call void @put(ptr %p)\n"
             "  br i1 %b, label %loop, label %end\nend:\n",
             "has_p does not hold", "holds f has_p loop\n"},
        Code{"OfAnotherKindAfterALoop", kPutAfterALoop, "has_end does not hold",
             "holds f has_end loop\n"},
        // After a loop something may be held, whatever is said of it.
        Code{"NoLineAfterALoop",
             "  br label %loop\n"
             "loop:\n  br i1 %b, label %loop, label %after\n"
             "after:\n  call void @look(ptr %x)\n",
             kMayTake, "takes_none look end\n"}),
    CaseName());

// After a loop the other rights may be had.
constexpr std::string_view kAfterALoop =
    "holds f has_d loop\n"
    "takes_none close_one free\ntakes_none close_one end\n";

// A descriptor is no address: 0 may be one, and -1 is none.
// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Descriptors, RightsTest,
    testing::Values(
        Code{"Closed",
             "  %d = call i32 @open_one()\n  %no = icmp eq i32 %d, -1\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  call void @read_one(i32 %d)\n"
             "  call void @close_one(i32 %d)\n  br label %end\nend:\n"},
        Code{"ClosedThoughItMayBeNone",
             "  %d = call i32 @open_one()\n  call void @close_one(i32 %d)\n",
             "close_one uses the right close of its parameter 0"},
        Code{"ClosedByWhatTakesNone",
             "  %d = call i32 @open_one()\n  call void @close_any(i32 %d)\n"},
        Code{"ZeroIsNotNone", "  call void @close_any(i32 0)\n",
             "close_any uses the right close of its parameter 0"},
        Code{"ClosedTwice",
             "  %d = call i32 @open_one()\n  %no = icmp eq i32 %d, -1\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  call void @close_one(i32 %d)\n"
             "  call void @close_one(i32 %d)\n  br label %end\nend:\n",
             "close_one uses the right close of its parameter 0"},
        // The number may be that of the second, and may be not.
        Code{"ReadAfterItsCloseAndAnotherOpen",
             "  %d = call i32 @open_one()\n  %no = icmp eq i32 %d, -1\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  call void @close_one(i32 %d)\n"
             "  %e = call i32 @open_one()\n"
             "  call void @read_one(i32 %d)\n  br label %end\nend:\n",
             "read_one uses the right close of its parameter 0"},
        Code{"NoneIsGivenNone",
             "  call void @open_same(i32 -1)\n"
             "  call void @close_one(i32 -1)\n",
             "close_one uses the right close of its parameter 0"},
        Code{"ClosedAfterALoop",
             "  %d = call i32 @open_one()\n  %no = icmp eq i32 %d, -1\n"
             "  br i1 %no, label %end, label %loop\n"
             "loop:\n  br i1 %b, label %loop, label %after\n"
             "after:\n  call void @close_one(i32 %d)\n"
             "  br label %end\nend:\n",
             "", kAfterALoop},
        // What `holds` says has a right is not -1, and may be 0.
        Code{"IsNotNoneAfterALoop",
             "  %d = call i32 @open_one()\n  %no = icmp eq i32 %d, -1\n"
             "  br i1 %no, label %end, label %loop\n"
             "loop:\n  br i1 %b, label %loop, label %after\n"
             "after:\n  %is = icmp eq i32 %d, -1\n"
             "  br i1 %is, label %none, label %end\n"
             "none:\n  call void @close_one(i32 1)\n  br label %end\nend:\n",
             "", kAfterALoop},
        Code{"MayBeZeroAfterALoop",
             "  %d = call i32 @open_one()\n  %no = icmp eq i32 %d, -1\n"
             "  br i1 %no, label %end, label %loop\n"
             "loop:\n  br i1 %b, label %loop, label %after\n"
             "after:\n  %is = icmp eq i32 %d, 0\n"
             "  br i1 %is, label %zero, label %end\n"
             "zero:\n  call void @close_one(i32 1)\n  br label %end\nend:\n",
             "close_one uses the right close of its parameter 0", kAfterALoop},
        Code{"GivenAndClosedIfThatFails",
             "  %d = call i32 @open_one()\n  %no = icmp eq i32 %d, -1\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  %e = call i32 @give_one(i32 %d)\n"
             "  %bad = icmp ne i32 %e, 0\n"
             "  br i1 %bad, label %failed, label %end\n"
             "failed:\n  call void @close_one(i32 %d)\n"
             "  br label %end\nend:\n"}),
    CaseName());

// Sends it, and puts it if that fails.
constexpr std::string_view kSent =
    "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
    "  br i1 %no, label %end, label %use\n"
    "use:\n  %e = call i32 @send(ptr %p)\n  %bad = icmp ne i32 %e, 0\n"
    "  br i1 %bad, label %failed, label %end\n"
    "failed:\n  call void @put(ptr %p)\n  br label %end\nend:\n";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Passed, RightsTest,
    testing::Values(
        Code{"SentAndPutIfThatFails", kSent},
        Code{"SentAndPut",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  %e = call i32 @send(ptr %p)\n"
             "  call void @put(ptr %p)\n  br label %end\nend:\n",
             kNotHad},
        Code{"SentAndPutIfThatWorks",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  %e = call i32 @send(ptr %p)\n  %bad = icmp ne i32 %e, 0\n"
             "  br i1 %bad, label %end, label %worked\n"
             "worked:\n  call void @put(ptr %p)\n  br label %end\nend:\n",
             kNotHad},
        Code{"SentTwice",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  %e = call i32 @send(ptr %p)\n"
             "  %again = call i32 @send(ptr %p)\n  br label %end\nend:\n",
             "send uses the right free of its parameter 0"},
        Code{"NullSent", "  %e = call i32 @send(ptr null)\n",
             "send uses the right free of its parameter 0"},
        // And where that fails, no null has a right.
        Code{"NullSentWhereItMayBe",
             "  %e = call i32 @send_any(ptr null)\n"
             "  call void @fill(ptr null)\n",
             "fill uses the right free of its parameter 0"},
        Code{"SentAndPutIfThatFailsOnAnyWay",
             "  %p = call ptr @make()\n  %e = call i32 @send_any(ptr %p)\n"
             "  %bad = icmp ne i32 %e, 0\n"
             "  br i1 %bad, label %failed, label %end\n"
             "failed:\n  call void @put(ptr %p)\n  br label %end\nend:\n"},
        // One way of the predicate is always true, but is not always taken.
        Code{"SentAndPutIfThatWorksOnAnyWay",
             "  %p = call ptr @make()\n  %e = call i32 @send_any(ptr %p)\n"
             "  %bad = icmp ne i32 %e, 0\n"
             "  br i1 %bad, label %end, label %worked\n"
             "worked:\n  call void @put(ptr %p)\n  br label %end\nend:\n",
             kNotHad},
        Code{"OneSentAsBoth",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  %e = call i32 @send_both(ptr %p, ptr %p)\n"
             "  br label %end\nend:\n",
             "send_both uses the right free of its parameter 1"},
        Code{"FilledAndPut",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  call void @fill(ptr %p)\n  call void @fill(ptr %p)\n"
             "  call void @put(ptr %p)\n  br label %end\nend:\n"},
        Code{"PutAndFilled",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  call void @put(ptr %p)\n  call void @fill(ptr %p)\n"
             "  br label %end\nend:\n",
             "fill uses the right free of its parameter 0"}),
    CaseName());

// The block is put before the loop if not `%b`, and after it if so.
constexpr std::string_view kPutBeforeOrAfterALoop =
    "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
    "  br i1 %no, label %end, label %any\n"
    "any:\n  br i1 %b, label %loop, label %before\n"
    "before:\n  call void @put(ptr %p)\n  br label %loop\n"
    "loop:\n  %c = icmp eq i64 %n, 1\n"
    "  br i1 %c, label %loop, label %after\n"
    "after:\n  br i1 %b, label %use, label %end\n"
    "use:\n  call void @put(ptr %p)\n  br label %end\nend:\n";

constexpr std::string_view kLost = "the right free of make at f/entry";

// What a right that has to be used asks for more.
class MustTest : public testing::TestWithParam<Code> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(MustTest, IsUsed) {
  Code code = GetParam();
  ASSERT_OK_AND_ASSIGN(Report may, ProveCode(code));
  code.must = "must";
  ASSERT_OK_AND_ASSIGN(Report must, ProveCode(code));
  std::string failures = FailuresOf(must);
  EXPECT_THAT(failures, Not(HasSubstr("no answer")));
  // Without `must` nothing is wrong.
  EXPECT_THAT(FailuresOf(may), Not(HasSubstr(":")));
  if (code.why.empty()) {
    EXPECT_THAT(failures, Not(HasSubstr(":")));
  } else {
    EXPECT_THAT(failures, HasSubstr(code.why));
  }
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, MustTest,
    testing::Values(
        Code{"MadeAndPut",
             "  %p = call ptr @make()\n  call void @put(ptr %p)\n"},
        Code{"MadeAndLost", "  %p = call ptr @make()\n", kLost},
        Code{"OpenedAndLost",
             "  %d = call i32 @open_one()\n  %is = icmp eq i32 %d, 0\n"
             "  br i1 %is, label %end, label %use\n"
             "use:\n  call void @close_any(i32 %d)\n  br label %end\nend:\n",
             "the right close of open_one at f/entry"},
        Code{"NoneOpened",
             "  %d = call i32 @open_one()\n  %no = icmp eq i32 %d, -1\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  call void @close_one(i32 %d)\n  br label %end\nend:\n"},
        Code{"NoneMade",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  call void @put(ptr %p)\n  br label %end\nend:\n"},
        Code{"LostOnOneWay",
             "  %p = call ptr @make()\n  br i1 %b, label %use, label %end\n"
             "use:\n  call void @put(ptr %p)\n  br label %end\nend:\n",
             kLost},
        Code{
            "PutByAnotherName",
            "  %p = call ptr @make()\n  %q = getelementptr i8, ptr %p, i64 %n\n"
            "  %same = icmp eq i64 %n, 0\n"
            "  br i1 %same, label %use, label %other\n"
            "use:\n  call void @put(ptr %q)\n  br label %end\n"
            "other:\n  call void @put(ptr %p)\n  br label %end\nend:\n"},
        Code{"GivenAndUsed",
             "  %v = alloca i64, align 8\n  call void @begin(ptr %v)\n  call "
             "void @stop(ptr %v)\n"},
        Code{"GivenTwice",
             "  %v = alloca i64, align 8\n  call void @begin(ptr %v)\n  call "
             "void @begin(ptr %v)\n"
             "  call void @stop(ptr %v)\n",
             "begin makes the right end of its parameter 0, which may have it"},
        // One of the two would be lost.
        Code{
            "GivenTwiceInOneCall",
            "  %v = alloca i64, align 8\n"
            "  call void @begin_both(ptr %v, ptr %v)\n"
            "  call void @stop(ptr %v)\n",
            "begin_both makes the right end of its parameter 1, which may have "
            "it"},
        Code{"GivenToTwoInOneCall",
             "  %v = alloca i64, align 8\n  %w = alloca i64, align 8\n"
             "  call void @begin_both(ptr %v, ptr %w)\n"
             "  call void @stop(ptr %v)\n  call void @stop(ptr %w)\n"},
        Code{"GivenToNothingInOneCall",
             "  call void @begin_both(ptr null, ptr null)\n"},
        Code{"SentAndPutIfThatFails", kSent},
        // What is passed back may have got one by the same call.
        Code{"PassedBackAndGivenInOneCall",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  %e = call i32 @swap(ptr %p, ptr %p)\n"
             "  call void @put(ptr %p)\n  br label %end\nend:\n",
             "swap makes the right free of its parameter 0, which may have it"},
        Code{"SentAndForgotten",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %use\n"
             "use:\n  %e = call i32 @send(ptr %p)\n  br label %end\nend:\n",
             "the right free of send at f/use"},
        Code{"OfTheCaller", "  call void @put(ptr %x)\n", "",
             "requires f x_has_it\n"},
        Code{"OfTheCallerAndLost", "  %is = icmp eq ptr %x, null\n",
             "the right free of f begins", "requires f x_has_it\n"},
        Code{"GivenToNull", "  call void @begin(ptr null)\n"},
        Code{"PutAfterALoop", kPutAfterALoop, "", "holds f has_p loop\n"},
        Code{"LostAfterALoop",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %loop\n"
             "loop:\n  br i1 %b, label %loop, label %after\n"
             "after:\n  %read = icmp eq ptr %p, null\n  br label %end\nend:\n",
             "the right free of f/loop", "holds f has_p loop\n"},
        // That a predicate asks for it says nothing.
        Code{"AskedForAndLost",
             "  %p = call ptr @make()\n  %no = icmp eq ptr %p, null\n"
             "  br i1 %no, label %end, label %loop\n"
             "loop:\n  br i1 %b, label %loop, label %after\n"
             "after:\n  %read = icmp eq ptr %p, null\n  br label %end\nend:\n",
             "the right free of f/loop", "holds f asks_p loop\n"},
        Code{"AnotherRightAskedFor",
             "  %p = call ptr @make()\n  br label %loop\n"
             "loop:\n  br i1 %b, label %loop, label %after\n"
             "after:\n  %read = icmp eq ptr %p, null\n",
             kLost, "holds f asks_end_of_p loop\n"},
        Code{"LostInALoop",
             "  %p = call ptr @make()\n  br label %loop\n"
             "loop:\n  br i1 %b, label %loop, label %end\nend:\n",
             kLost},
        Code{"MadeInEachTurn",
             "  br label %loop\n"
             "loop:\n  %p = call ptr @make()\n"
             "  br i1 %b, label %loop, label %end\n"
             "end:\n  call void @put(ptr %p)\n",
             "the right free of make at f/loop"},
        Code{"MadeAndPutInEachTurn",
             "  br label %loop\n"
             "loop:\n  %p = call ptr @make()\n  call void @put(ptr %p)\n"
             "  br i1 %b, label %loop, label %end\nend:\n"},
        Code{"PutBeforeOrAfterALoop", kPutBeforeOrAfterALoop, "",
             "holds f has_p_as_b loop\n"},
        // Where nothing asks for it, it is known to be gone.
        Code{"PutBeforeOrAfterALoopThatAsksIfSo", kPutBeforeOrAfterALoop, "",
             "holds f has_p_if_b loop\n"}),
    CaseName());

TEST(RightsSolverTest, NoProofGoesOnWithoutAnAnswer) {
  for (const Code &code : {
           Code{.name = "TwoPut",
                .body = "  %p = call ptr @make()\n  %q = call ptr @make()\n"
                        "  call void @put(ptr %p)\n  call void @put(ptr %q)\n"},
           Code{.name = "PutAfterALoop",
                .body = kPutAfterALoop,
                .spec = "holds f has_p loop\n",
                .must = "must"},
           Code{.name = "PutByAnotherName",
                .body =
                    "  %p = call ptr @make()\n"
                    "  %q = getelementptr i8, ptr %p, i64 %n\n"
                    "  %same = icmp eq i64 %n, 0\n"
                    "  br i1 %same, label %use, label %end\n"
                    "use:\n  call void @put(ptr %q)\n  br label %end\nend:\n",
                .must = "must"},
           Code{.name = "PassedAndGivenToAnother",
                .body = "  %p = call ptr @make()\n"
                        "  %no = icmp eq ptr %p, null\n"
                        "  br i1 %no, label %end, label %use\n"
                        "use:\n  %e = call i32 @swap(ptr %p, ptr %x)\n"
                        "  br label %end\nend:\n",
                .must = "must"},
           Code{.name = "GivenToTwo",
                .body = "  %v = alloca i64, align 8\n"
                        "  call void @begin(ptr %v)\n"
                        "  call void @begin(ptr %x)\n",
                .must = "must"},
       }) {
    absl::Status status = absl::InternalError("not run");
    for (int left = 0; !status.ok(); ++left) {
      FailingSolver solver(left);
      status = ProveWith(solver, code).status();
      // None that was refused is passed over.
      EXPECT_EQ(status.ok(), !solver.has_refused()) << code.name << left;
      if (!status.ok()) {
        EXPECT_THAT(absl::StrCat(status), HasSubstr("no solver")) << code.name;
      }
    }
  }
}

constexpr std::string_view kMade = "  %p = call ptr @make()\n";
constexpr std::string_view kSilent = " stands in for what may take the right ";

// A stand-in says what becomes of a right, as what it stands in for may free
// what it is given.
TEST(StandInTest, SaysWhatBecomesOfARight) {
  for (const auto &[call, spec, is_proven] : std::initializer_list<
           std::tuple<std::string_view, std::string_view, bool>>{
           {"quiet", "stand_in quiet\n", false},
           {"quiet", "stand_in quiet\ntakes_none quiet free\n", true},
           {"hands_on", "stand_in hands_on\n", true},
           // What is not followed into, and takes none, says nothing of it.
           {"looks", "stand_in looks\ntrusted look\ntakes_none look free\n",
            false},
           // Its parameter has the name of what takes one.
           {"points", "stand_in points\n", false}}) {
    std::string body = absl::StrCat(kMade, "  call void @", call,
                                    "(ptr %p)\n  call void @put(ptr null)\n");
    ASSERT_OK_AND_ASSIGN(Report report,
                         ProveCode({.name = call, .body = body, .spec = spec}));
    EXPECT_THAT(FailuresOf(report),
                FailsAs(is_proven ? "" : absl::StrCat(call, kSilent, "free")))
        << spec;
  }
  // Where none is had, none is taken. What it says is not proven all the same.
  ASSERT_OK_AND_ASSIGN(Report report,
                       ProveCode({.name = "NoneIsHad",
                                  .body = "  call void @quiet(ptr %x)\n",
                                  .spec = "stand_in quiet\n"
                                          "takes_none quiet end\n"}));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  EXPECT_THAT(report.pairs(), Contains("takes_none quiet end"));
}

// It takes one by what it calls, and then it doesn't take none.
TEST(StandInTest, TakesARightByACallAlone) {
  EXPECT_THAT(
      absl::StrCat(ProveCode({.name = "Wrong",
                              .body = "  call void @quiet(ptr %x)\n",
                              .spec = "stand_in quiet\nuses free quiet 0\n"})
                       .status()),
      HasSubstr("quiet is not trusted"));
  constexpr std::string_view kChanges =
      "put changes the right free, and through has a line `takes_none`";
  for (const auto &[call, spec, why] : std::initializer_list<
           std::tuple<std::string_view, std::string_view, std::string_view>>{
           {"through", "takes_none through free\n", kChanges},
           // It takes none of another one.
           {"through", "takes_none through end\n",
            "through stands in for what may take the right free"},
           // What needs a right leaves it.
           {"reads",
            "takes_none reads free\ntrusted fill\nneeds free fill 0\n"
            "takes_none fill end\n",
            ""}}) {
    ASSERT_OK_AND_ASSIGN(
        Report report,
        ProveCode({.name = call,
                   .body = absl::StrCat(
                       kMade,
                       "  %no = icmp eq ptr %p, null\n"
                       "  br i1 %no, label %end, label %use\nuse:\n"
                       "  call void @",
                       call,
                       "(ptr %p)\n"
                       "  call void @put(ptr null)\n  br label %end\nend:\n"),
                   .spec = absl::StrCat("stand_in ", call, "\n", spec)}));
    EXPECT_THAT(FailuresOf(report), FailsAs(why)) << spec;
  }
}

// The predicate is asked of the memory that the call leaves.
TEST(PassedTest, IsPassedByWhatTheCallLeaves) {
  for (std::string_view line : {"", "changes_nothing try_put\n"}) {
    ASSERT_OK_AND_ASSIGN(
        Report report,
        ProveCode(
            {.name = "Passed",
             .body = "  store i32 0, ptr @state, align 4\n"
                     "  %p = call ptr @make()\n"
                     "  %no = icmp eq ptr %p, null\n"
                     "  br i1 %no, label %end, label %use\nuse:\n"
                     "  store i32 0, ptr @state, align 4\n"
                     "  call void @try_put(ptr %p)\n"
                     "  call void @put(ptr %p)\n  br label %end\nend:\n",
             .spec = absl::StrCat("trusted try_put\ntakes_none try_put end\n"
                                  "passes free try_put 0 unless is_idle\n",
                                  line)}));
    EXPECT_THAT(FailuresOf(report), FailsAs(line.empty() ? kNotHad : ""));
  }
}

// A guarantee can't say what becomes of a right, so that is proven of no `F`.
TEST(RightsReportTest, HasWhatTheStandInOfAProvenOneSays) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveCode({.name = "Proven",
                 .body = "  %p = call ptr @make()\n"
                         "  call void @quiet(ptr %p)\n"
                         "  call void @hands_on(ptr %p)\n"
                         "  call void @put(ptr null)\n",
                 .spec = "stand_in quiet of peek\ntakes_none quiet free\n"
                         "stand_in hands_on of release\n"
                         "takes_none hands_on end\n"}));
  EXPECT_THAT(FailuresOf(report), Not(HasSubstr(":")));
  EXPECT_THAT(
      report.assumptions,
      IsSupersetOf({Pair("takes_none peek free",
                         ElementsAre("peek takes no right free, as quiet "
                                     "says")),
                    Pair("rights release free",
                         ElementsAre("release does to each right free what "
                                     "hands_on does"))}));
  EXPECT_THAT(report.pairs(), Contains("takes_none release end"));
  // It is said of no right that the stand-in is silent on.
  EXPECT_THAT(report.pairs(), Not(Contains("rights peek end")));
  EXPECT_THAT(report.pairs(), Not(Contains("takes_none quiet free")));
}

TEST(RightsReportTest, HasWhatIsSaidOfAFunction) {
  ASSERT_OK_AND_ASSIGN(
      Report report,
      ProveCode({.name = "All",
                 .body = "  %p = call ptr @make()\n  call void @look(ptr %p)\n"
                         "  call void @begin(ptr %x)\n"
                         "  call void @put(ptr %p)\n"
                         "  %q = call ptr @renew(ptr %x)\n"
                         "  call void @fill(ptr %x)\n"
                         "  %e = call i32 @send(ptr %x)\n",
                 .spec = "takes_none look free\ntakes_none look end\n"
                         "takes_none begin free\nowed renew\n"
                         "makes free renew\ntakes_none renew end\n"}));
  for (std::string_view pair :
       {"makes make free", "makes begin end", "uses put free",
        "takes_none look free", "takes_none look end", "takes_none put end",
        // What has a source is not trusted.
        "owed renew", "owed makes renew free", "owed takes_none renew end"}) {
    EXPECT_THAT(report.pairs(), Contains(pair));
  }
  EXPECT_THAT(
      report.assumptions,
      IsSupersetOf(
          {Pair("makes make free",
                ElementsAre("make returns what has a right free that nothing "
                            "else has")),
           Pair("makes begin end",
                ElementsAre("begin gives its parameter 0 a right end")),
           Pair("uses put free",
                ElementsAre("put takes the right free of parameter 0 and of no "
                            "other without a line")),
           Pair("needs fill free",
                ElementsAre("fill leaves the right free of parameter 0")),
           Pair("passes send free",
                ElementsAre("send takes the right free of parameter 0, but "
                            "where failed holds, and no other without a "
                            "line")),
           Pair("takes_none look free",
                ElementsAre("look takes no right free"))}));
}

struct Wrong {
  std::string_view spec;
  std::string_view why;
};

class WrongRightsTest : public testing::TestWithParam<Wrong> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(WrongRightsTest, IsAnError) {
  absl::StatusOr<Report> report =
      ProveCode({.name = "Wrong",
                 .body = "  call void @look(ptr null)\n"
                         "  %r = call ptr @renew(ptr %x)\n",
                 .spec = absl::StrCat("trusted renew\n", GetParam().spec)});
  EXPECT_THAT(absl::StrCat(report.status()), HasSubstr(GetParam().why));
}

// What is no address and no number of 64 bits can't have a right.
class TypeOfRightTest : public testing::TestWithParam<Wrong> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(TypeOfRightTest, IsAnAddressOrANumber) {
  absl::StatusOr<Report> report = ProveCode(
      {.name = "Type",
       .body = "  %w = call i128 @wide(i128 1, i64 1)\n"
               "  %r = call double @real(double 1.0)\n"
               "  %b = call {i64, i64} @both_of(ptr byval(%struct.two) align 8 "
               "%x, {i64, i64} zeroinitializer)\n",
       .spec = absl::StrCat("trusted wide\ntrusted real\ntrusted both_of\n",
                            GetParam().spec)});
  EXPECT_THAT(absl::StrCat(report.status()), HasSubstr(GetParam().why));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, TypeOfRightTest,
    testing::Values(
        Wrong{"makes free wide", "what wide returns is no address"},
        Wrong{"uses free wide 0", "parameter 0 of wide is no address"},
        Wrong{"makes free real", "what real returns is no address"},
        Wrong{"makes free real 0", "parameter 0 of real is no address"},
        Wrong{"makes free both_of", "what both_of returns is no address"},
        Wrong{"uses free both_of 0", "parameter 0 of both_of is no address"},
        Wrong{"uses free both_of 1", "parameter 1 of both_of is no address"}));

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, WrongRightsTest,
    testing::Values(
        Wrong{"right free", "two lines `right free`"},
        Wrong{"right other may", "an unknown line"},
        Wrong{"right other must 1", "an unknown line"},
        Wrong{"right other none", "an unknown line"},
        Wrong{"right other none -1", "an unknown line"},
        Wrong{"right other none i32", "an unknown line"},
        Wrong{"right other none i32 1 must", "an unknown line"},
        Wrong{"right other some i32 1", "an unknown line"},
        Wrong{"right other none u32 1", "an unknown line"},
        Wrong{"right other none i 1", "an unknown line"},
        Wrong{"right other none i0 0", "an unknown line"},
        Wrong{"right other none i65 0", "an unknown line"},
        Wrong{"right other none i32 x", "no number: x"},
        Wrong{"right other none i32 4294967296", "4294967296 is no i32"},
        Wrong{"right other none i32 -2147483649", "-2147483649 is no i32"},
        Wrong{"right other must none i32 -1\nuses other look 0",
              "parameter 0 of look is no i32"},
        Wrong{"uses other look 0", "no line `right other`"},
        Wrong{"takes_none look other", "no line `right other`"},
        Wrong{"takes_none look", "an unknown line"},
        Wrong{"uses free look", "an unknown line"},
        Wrong{"uses free look or_none", "an unknown line"},
        Wrong{"uses free look x", "no number: x"},
        Wrong{"makes free look 0 1", "an unknown line"},
        Wrong{"makes free look x", "no number: x"},
        Wrong{"makes free", "an unknown line"},
        Wrong{"needs free", "an unknown line"},
        Wrong{"passes free", "an unknown line"},
        Wrong{"passes free look 0", "an unknown line"},
        Wrong{"passes free look 0 unless", "an unknown line"},
        Wrong{"passes free look 0 1 unless has_p", "an unknown line"},
        Wrong{"passes free look 0 or_not unless has_p", "an unknown line"},
        Wrong{"passes free look 0 if has_p", "an unknown line"},
        Wrong{"passes free look x unless has_p", "no number: x"},
        Wrong{"passes free look 0 or_none unless nothing",
              "no predicate nothing"},
        Wrong{"passes free look 0 or_none unless is_odd",
              "is_odd takes other than what look is given and returns"},
        Wrong{"passes free look 0 or_none unless part_is_had",
              "a right without a name"},
        Wrong{"passes free look 0 unless has_p\nmakes free look 0",
              "two lines say of the right free what look does"},
        Wrong{"makes free look 0\npasses free look 0 unless has_p",
              "two lines say of the right free what look does"},
        Wrong{"needs free look 0\nuses free look 0",
              "two lines say of the right free what look does"},
        Wrong{"uses free look 0\nneeds free look 0",
              "two lines say of the right free what look does"},
        Wrong{"uses free", "an unknown line"},
        Wrong{"uses free has_p 0", "has_p is not trusted"},
        Wrong{"takes_none has_p free", "has_p is not trusted"},
        Wrong{"uses free look 1", "look has no parameter 1"},
        Wrong{"makes free look", "what look returns is no address"},
        Wrong{"uses free look 0\nuses free look 0 or_none",
              "two lines say of the right free what look does"},
        Wrong{"uses free look 0\ntakes_none look free",
              "look takes the right free, and a line says that it takes none"},
        Wrong{"makes free renew\nmakes free renew 0",
              "renew makes the right free of what it returns and of a "
              "parameter, which may be one"},
        // What it is given and what it returns may have one, in any order.
        Wrong{"makes free renew\nuses free renew 0\nuses free renew 0",
              "two lines say of the right free what renew does"},
        Wrong{"makes free renew 0\nmakes free renew",
              "renew makes the right free of what it returns and of a "
              "parameter, which may be one"},
        Wrong{"requires look odd_is_had", "no line `right odd`"},
        Wrong{"requires look unnamed_is_had", "a right without a name"},
        Wrong{"requires look part_is_had", "a right without a name"},
        Wrong{"requires look changed_is_had", "a right without a name"},
        Wrong{"requires look elsewhere_is_had", "a right without a name"}));

}  // namespace
}  // namespace bedrock
