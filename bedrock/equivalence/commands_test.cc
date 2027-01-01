// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The commands that equivalence.bzl runs, from their arguments to what
// they write.
//
// No proof was tried: a command is a process with files, which no model of the
// prover has. What they run is proven or tested in the tests beside this one.
#include <sys/wait.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::AllOf;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::Not;
using ::testing::StartsWith;

// source: the arguments of mutants_main.
constexpr size_t kFunction = 4;
constexpr size_t kEach = 5;

constexpr std::string_view kBefore = R"(
%struct.a = type { i32 }
declare void @outside()
define i32 @f(i32 %x) {
entry:
  %sum = add i32 %x, 1
  ret i32 %sum
}
)";
constexpr std::string_view kNow = R"(
%struct.a = type { i32 }
declare void @outside()
define i32 @f(i32 %x) {
entry:
  %other = xor i32 %x, -1
  %sum = sub i32 0, %other
  ret i32 %sum
}
)";
constexpr std::string_view kOther = R"(
%struct.a = type { i32 }
declare void @outside()
define i32 @f(i32 %x) {
entry:
  %sum = add i32 %x, 2
  ret i32 %sum
}
)";
constexpr std::string_view kSpec = "entry f\nfield struct.a 0 5:6\n";

struct Outcome {
  int code = 0;
  std::string output;
};

absl::StatusOr<Outcome> Execute(const std::string &program,
                                std::vector<std::string> arguments) {
  arguments.insert(arguments.begin(), program);
  ASSIGN_OR_RETURN(ProgramRun run,
                   RunProgram(program, arguments, Capture::kOutput));
  return Outcome{.code = WEXITSTATUS(run.wait_status),
                 .output = std::move(run.output)};
}

auto Fails(std::string_view why) {
  return AllOf(Field(&Outcome::code, 1),
               Field(&Outcome::output, HasSubstr(why)));
}

class CommandsTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_THAT(WriteStringToFile(In("before"), kBefore), IsOk());
    ASSERT_THAT(WriteStringToFile(In("now"), kNow), IsOk());
    ASSERT_THAT(WriteStringToFile(In("other"), kOther), IsOk());
    ASSERT_THAT(WriteStringToFile(In("spec"), kSpec), IsOk());
    ASSERT_THAT(WriteStringToFile(In("wrong"), "wrong\n"), IsOk());
  }

  static std::string In(std::string_view name) {
    return absl::StrCat(testing::TempDir(), "/", name);
  }

  // The arguments, with each name of a file for its path.
  static std::vector<std::string> Paths(std::vector<std::string> names) {
    for (std::string &name : names) name = In(name);
    names.insert(names.begin(), Z3_PATH);
    return names;
  }
};

TEST_F(CommandsTest, AComparisonIsWritten) {
  ASSERT_OK_AND_ASSIGN(
      Outcome done,
      Execute(COMPARE_PATH, Paths({"before", "now", "spec", "out"})));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(std::string report, ReadFileToString(In("out")));
  EXPECT_THAT(report,
              AllOf(StartsWith("same\nsame f: 1 places, 1 paths\n"),
                    HasSubstr("may differ: member 0 of struct.a may be 6"),
                    HasSubstr("pair: field struct.a member 0\nassumed: "),
                    HasSubstr(" questions\n")));
  ASSERT_THAT(WriteStringToFile(In("left"), "field struct.a member 0\n"),
              IsOk());
  ASSERT_OK_AND_ASSIGN(
      done, Execute(REPORT_PATH, {"property", In("out"), In("left")}));
  EXPECT_EQ(done.code, 0) << done.output;
  EXPECT_EQ(done.output, report);
  // Without a file nothing may be taken for granted.
  ASSERT_OK_AND_ASSIGN(done, Execute(REPORT_PATH, {"same", In("out")}));
  EXPECT_THAT(done, Fails("not in the file: field struct.a member 0\n"));
  ASSERT_THAT(WriteStringToFile(In("left"), "same\n"), IsOk());
  ASSERT_OK_AND_ASSIGN(done, Execute(REPORT_PATH, {"same", In("left")}));
  EXPECT_EQ(done.code, 0) << done.output;
  // Only changes have names.
  ASSERT_OK_AND_ASSIGN(done, Execute(REPORT_PATH, {"same", In("out"), "a"}));
  EXPECT_THAT(done, Fails("This is not as the test says."));
}

TEST_F(CommandsTest, AComparisonSaysWhatDiffers) {
  ASSERT_OK_AND_ASSIGN(
      Outcome done,
      Execute(COMPARE_PATH, Paths({"before", "other", "spec", "out"})));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(std::string report, ReadFileToString(In("out")));
  EXPECT_THAT(report,
              AllOf(StartsWith("not proven\nnot proven f: 1 places, 1 paths\n"),
                    HasSubstr("  f/entry: the results differ: ")));
  ASSERT_OK_AND_ASSIGN(done, Execute(REPORT_PATH, {"same", In("out")}));
  EXPECT_THAT(done, Fails("This is not as the test says."));
}

TEST_F(CommandsTest, TheChangesOfAFunctionAreCounted) {
  std::vector<std::string> arguments = Paths({"before", "other", "spec"});
  arguments.insert(arguments.end(), {"f", "1", In("out")});
  ASSERT_OK_AND_ASSIGN(Outcome done, Execute(MUTANTS_PATH, arguments));
  EXPECT_THAT(done, Fails("f is not proven as it is"));
  arguments[2] = In("before");
  ASSERT_OK_AND_ASSIGN(done, Execute(MUTANTS_PATH, arguments));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(std::string report, ReadFileToString(In("out")));
  EXPECT_EQ(report, "found 2 of 2\n");
  ASSERT_OK_AND_ASSIGN(done, Execute(REPORT_PATH, {"mutants", In("out")}));
  EXPECT_EQ(done.code, 0);
  // Every second one.
  arguments[kEach] = "2";
  ASSERT_OK_AND_ASSIGN(done, Execute(MUTANTS_PATH, arguments));
  ASSERT_OK_AND_ASSIGN(report, ReadFileToString(In("out")));
  EXPECT_EQ(report, "found 1 of 1\n");
}

// A program that says what holds in `f`, and one that does more than it needs.
constexpr std::string_view kHeld = R"(
define i32 @f(i32 %x) {
entry:
  %unused = add i32 %x, 3
  br label %next
next:
  %sum = add i32 %x, 1
  ret i32 %sum
}
define i32 @is_any(i32 %x) {
entry:
  ret i32 1
}
)";

TEST_F(CommandsTest, AChangeThatDoesTheSameIsNamed) {
  ASSERT_THAT(WriteStringToFile(In("held"), kHeld), IsOk());
  ASSERT_THAT(WriteStringToFile(In("held_spec"),
                                "requires f is_any\nholds f is_any next\n"),
              IsOk());
  std::vector<std::string> arguments = Paths({"held", "held", "held_spec"});
  arguments.insert(arguments.end(), {"f", "1", In("out")});
  ASSERT_OK_AND_ASSIGN(Outcome done, Execute(MUTANTS_PATH, arguments));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(std::string report, ReadFileToString(In("out")));
  EXPECT_THAT(report, AllOf(StartsWith("found 2 of 4\n"),
                            HasSubstr("not found: entry 0: add is sub\n"),
                            HasSubstr("not found: entry 0: 3 is one more\n")));
}

TEST_F(CommandsTest, AChangeIsNotFoundOnlyIfItIsNamed) {
  auto judge = [](std::string_view report,
                  std::vector<std::string> names) -> absl::StatusOr<int> {
    RETURN_IF_ERROR(WriteStringToFile(In("report"), report));
    names.insert(names.begin(), {"mutants", In("report")});
    ASSIGN_OR_RETURN(Outcome done, Execute(REPORT_PATH, names));
    return done.code;
  };
  constexpr std::string_view kTwo =
      "found 1 of 3\nnot found: b\nnot found: a\n";
  EXPECT_THAT(judge(kTwo, {"a", "b"}), IsOkAndHolds(0));
  EXPECT_THAT(judge(kTwo, {"a"}), IsOkAndHolds(1));
  EXPECT_THAT(judge("found 1 of 1\n", {"a"}), IsOkAndHolds(1));
  EXPECT_THAT(judge("found 0 of 0\n", {}), IsOkAndHolds(1));
  EXPECT_THAT(judge("", {}), IsOkAndHolds(1));
}

TEST_F(CommandsTest, WhatIsOwedIsNotCalledAssumed) {
  constexpr std::string_view kProgram =
      "declare void @logs()\ndefine i1 @f() {\nentry:\n"
      "  call void @logs()\n  ret i1 true\n}\n";
  ASSERT_THAT(WriteStringToFile(In("logs"), kProgram), IsOk());
  ASSERT_THAT(WriteStringToFile(In("owes"), "true f\nowed logs\n"), IsOk());
  ASSERT_OK_AND_ASSIGN(Outcome done,
                       Execute(COMPARE_PATH, Paths({"logs", "owes", "out"})));
  EXPECT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(ReadFileToString(In("out")),
              IsOkAndHolds(HasSubstr("\npair: owed logs\nowed: logs returns")));
}

// Two claims, of which one is false.
constexpr std::string_view kClaims = R"(
define i1 @is_small(i8 %a) {
entry:
  %b = icmp ult i8 %a, 9
  ret i1 %b
}
define i1 @is_itself(i8 %a) {
entry:
  %b = icmp eq i8 %a, %a
  ret i1 %b
}
)";

TEST_F(CommandsTest, AClaimIsDisprovedOnlyByACaseOfItsOwn) {
  auto judge = [](std::string_view claim,
                  std::string_view check) -> absl::StatusOr<int> {
    ASSIGN_OR_RETURN(Outcome done, Execute(REPORT_PATH, {"disproved", In("out"),
                                                         std::string(claim),
                                                         std::string(check)}));
    return done.code;
  };
  ASSERT_THAT(WriteStringToFile(In("claims"), kClaims), IsOk());
  ASSERT_THAT(WriteStringToFile(In("both"), "true is_small\ntrue is_itself\n"),
              IsOk());
  std::vector<std::string> arguments = Paths({"claims", "both", "out"});
  arguments.insert(arguments.begin(), "--only=is_small");
  ASSERT_OK_AND_ASSIGN(Outcome done, Execute(COMPARE_PATH, arguments));
  ASSERT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(judge("is_small", "the results differ"), IsOkAndHolds(0));
  EXPECT_THAT(judge("is_small", "may be undefined"), IsOkAndHolds(1));
  EXPECT_THAT(judge("is_itself", "the results differ"), IsOkAndHolds(1));
  // A name that only begins as the claim's.
  EXPECT_THAT(judge("is", "the results differ"), IsOkAndHolds(1));
  arguments[0] = "--only=is_itself";
  ASSERT_OK_AND_ASSIGN(done, Execute(COMPARE_PATH, arguments));
  ASSERT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(judge("is_itself", "the results differ"), IsOkAndHolds(1));

  constexpr std::string_view kHead =
      "not proven\nnot proven f: 1 places, 1 paths\n";
  constexpr std::string_view kCase = "  f/b: g does not hold\n";
  constexpr std::string_view kNoAnswer =
      "  f/a: g does not hold (the solver has no answer)\n";
  constexpr std::string_view kNotFollowed =
      "  f/a: UNIMPLEMENTED: a call of a pointer\n";
  constexpr std::string_view kAnother =
      "not proven h: 1 places, 1 paths\n  h/a: g does not hold\n";
  for (const auto &[report, code] : {
           std::pair(absl::StrCat(kHead, kNoAnswer, kCase), 0),
           std::pair(absl::StrCat(kHead, kNoAnswer), 1),
           std::pair(absl::StrCat(kHead, kNotFollowed), 1),
           std::pair(absl::StrCat(kHead, kCase, kAnother), 1),
           std::pair(absl::StrCat("same\n", kCase), 1),
           std::pair(std::string(), 1),
       }) {
    ASSERT_THAT(WriteStringToFile(In("out"), report), IsOk());
    EXPECT_THAT(judge("f", "g does not hold"), IsOkAndHolds(code)) << report;
  }
  // It names one claim and one failure.
  ASSERT_OK_AND_ASSIGN(done,
                       Execute(REPORT_PATH, {"disproved", In("out"), "f"}));
  EXPECT_THAT(done, Fails("usage: "));
}

// It does what nothing defines on its first way, and is wrong on the other.
// `is_never` is wrong only where it has done that, and the first way of
// `is_odd` comes to what can't be read.
constexpr std::string_view kWrongLater = R"(
define i1 @is_wrong(i64 %a) {
entry:
  %few = icmp ult i64 %a, 9
  br i1 %few, label %undefined, label %defined
undefined:
  %b = udiv i64 9, %a
  ret i1 true
defined:
  %c = icmp ne i64 %a, 77
  ret i1 %c
}
define i1 @is_never(i64 %a) {
entry:
  %b = udiv i64 9, %a
  %c = icmp ne i64 %a, 0
  ret i1 %c
}
define i64 @odd() {
entry:
  what
}
define i1 @is_odd(i64 %a) {
entry:
  %few = icmp ult i64 %a, 9
  br i1 %few, label %unread, label %read
unread:
  %b = call i64 @odd()
  ret i1 true
read:
  %c = icmp ne i64 %a, 77
  ret i1 %c
}
)";

TEST_F(CommandsTest, AClaimIsDisprovedOnAnotherWayThanWhatIsUndefined) {
  ASSERT_THAT(WriteStringToFile(In("claims"), kWrongLater), IsOk());
  ASSERT_THAT(WriteStringToFile(In("both"),
                                "true is_wrong\ntrue is_never\ntrue is_odd\n"),
              IsOk());
  auto judge = [&](std::string_view claim,
                   std::vector<std::string> options) -> absl::StatusOr<int> {
    options.insert(options.begin(), absl::StrCat("--only=", claim));
    for (std::string &path : Paths({"claims", "both", "out"})) {
      options.push_back(std::move(path));
    }
    ASSIGN_OR_RETURN(Outcome done, Execute(COMPARE_PATH, options));
    if (done.code != 0) return done.code;
    ASSIGN_OR_RETURN(
        done, Execute(REPORT_PATH, {"disproved", In("out"), std::string(claim),
                                    "the results differ"}));
    return done.code;
  };
  EXPECT_THAT(judge("is_wrong", {"--until=the results differ"}),
              IsOkAndHolds(0));
  EXPECT_THAT(judge("is_wrong", {}), IsOkAndHolds(1));
  EXPECT_THAT(judge("is_odd", {"--until=the results differ"}), IsOkAndHolds(0));
  // Of what comes after it, nothing is said where it is undefined.
  EXPECT_THAT(judge("is_never", {"--until=the results differ"}),
              IsOkAndHolds(1));
}

TEST_F(CommandsTest, EachClaimGoesOnUntilACaseOfItsOwn) {
  ASSERT_THAT(WriteStringToFile(In("claims"), kWrongLater), IsOk());
  auto judge = [&](std::string_view spec,
                   std::vector<std::string> options) -> absl::StatusOr<int> {
    RETURN_IF_ERROR(WriteStringToFile(In("wrong"), spec));
    for (std::string &path : Paths({"claims", "wrong", "out"})) {
      options.push_back(std::move(path));
    }
    ASSIGN_OR_RETURN(Outcome done, Execute(COMPARE_PATH, options));
    EXPECT_EQ(done.code, 0) << done.output;
    ASSIGN_OR_RETURN(done, Execute(REPORT_PATH, {"all_disproved", In("out"),
                                                 "the results differ"}));
    return done.code;
  };
  std::string until = "--until=the results differ";
  EXPECT_THAT(judge("true is_wrong\ntrue is_odd\n", {until}), IsOkAndHolds(0));
  EXPECT_THAT(judge("true is_wrong\ntrue is_odd\n", {}), IsOkAndHolds(1));
  // One that fails in another way alone is not made up for by the others.
  EXPECT_THAT(judge("true is_wrong\ntrue is_never\ntrue is_odd\n", {until}),
              IsOkAndHolds(1));
}

TEST_F(CommandsTest, EachClaimIsDisprovedByACaseOfItsOwn) {
  auto judge = [](std::string_view check) -> absl::StatusOr<int> {
    ASSIGN_OR_RETURN(
        Outcome done,
        Execute(REPORT_PATH, {"all_disproved", In("out"), std::string(check)}));
    return done.code;
  };
  ASSERT_THAT(WriteStringToFile(In("claims"), kClaims), IsOk());
  for (const auto &[spec, code] : {
           std::pair(std::string_view("true is_small\n"), 0),
           std::pair(std::string_view("true is_itself\n"), 1),
           std::pair(std::string_view("true is_small\ntrue is_itself\n"), 1),
       }) {
    ASSERT_THAT(WriteStringToFile(In("wrong"), spec), IsOk());
    ASSERT_OK_AND_ASSIGN(
        Outcome done, Execute(COMPARE_PATH, Paths({"claims", "wrong", "out"})));
    ASSERT_EQ(done.code, 0) << done.output;
    EXPECT_THAT(judge("the results differ"), IsOkAndHolds(code)) << spec;
  }

  constexpr std::string_view kHead = "not proven\n";
  constexpr std::string_view kOne =
      "not proven f: 1 places, 1 paths\n  f/b: g does not hold\n";
  constexpr std::string_view kTwo =
      "not proven h: 1 places, 1 paths\n  h/a: g does not hold\n";
  // The second has a case, but not by this check, or none.
  constexpr std::string_view kByAnother =
      "not proven h: 1 places, 1 paths\n  h/a: may be undefined\n";
  constexpr std::string_view kNoAnswer =
      "not proven h: 1 places, 1 paths\n"
      "  h/a: g does not hold (the solver has no answer)\n";
  constexpr std::string_view kNoLine = "not proven h: 1 places, 1 paths\n";
  for (const auto &[report, code] : {
           std::pair(absl::StrCat(kHead, kOne, kTwo), 0),
           // Of a claim that is split into cases, one is enough.
           std::pair(absl::StrCat(kHead, "same f: 1 places, 1 paths\n", kOne),
                     0),
           std::pair(absl::StrCat(kHead, kOne, kByAnother), 1),
           std::pair(absl::StrCat(kHead, kByAnother, kOne), 1),
           std::pair(absl::StrCat(kHead, kOne, kNoAnswer), 1),
           std::pair(absl::StrCat(kHead, kOne, kNoLine), 1),
           std::pair(absl::StrCat("same\n", kOne), 1),
           std::pair(absl::StrCat(kHead, kOne, "same h: 1 places, 1 paths\n"),
                     1),
           std::pair(std::string(kHead), 1),
           std::pair(std::string("same\n"), 1),
           std::pair(std::string(), 1),
       }) {
    ASSERT_THAT(WriteStringToFile(In("out"), report), IsOk());
    EXPECT_THAT(judge("g does not hold"), IsOkAndHolds(code)) << report;
  }
  // It names one failure, and no claim.
  ASSERT_OK_AND_ASSIGN(Outcome done,
                       Execute(REPORT_PATH, {"all_disproved", In("out")}));
  EXPECT_THAT(done, Fails("usage: "));
}

TEST_F(CommandsTest, WhatIsMissingOrWrongIsAnError) {
  // Each file in turn, once missing and once with what is none.
  std::vector<std::string> good = {"before", "now", "spec"};
  for (size_t i = 0; i < good.size(); ++i) {
    for (std::string_view name : {"missing", "wrong"}) {
      std::vector<std::string> names = good;
      names[i] = name;
      std::vector<std::string> arguments = Paths(names);
      SCOPED_TRACE(absl::StrCat(i, " ", name));
      std::vector<std::string> mutants = arguments;
      mutants.insert(mutants.end(), {"f", "1", In("out")});
      arguments.push_back(In("out"));
      ASSERT_OK_AND_ASSIGN(Outcome done, Execute(COMPARE_PATH, arguments));
      EXPECT_THAT(done, Fails("equivalence: "));
      ASSERT_OK_AND_ASSIGN(done, Execute(MUTANTS_PATH, mutants));
      EXPECT_THAT(done, Fails("mutants: "));
    }
  }
  std::vector<std::string> mutants = Paths({"before", "now", "spec"});
  mutants.insert(mutants.end(), {"none", "1", In("out")});
  ASSERT_OK_AND_ASSIGN(Outcome done, Execute(MUTANTS_PATH, mutants));
  EXPECT_THAT(done, Fails("no function none"));
  for (std::string_view each : {"0", "x"}) {
    mutants[kFunction] = "f";
    mutants[kEach] = each;
    ASSERT_OK_AND_ASSIGN(done, Execute(MUTANTS_PATH, mutants));
    EXPECT_THAT(done, Fails("mutants: "));
  }
  // A program that is no solver.
  mutants[0] = REPORT_PATH;
  mutants[kEach] = "1";
  ASSERT_OK_AND_ASSIGN(done, Execute(MUTANTS_PATH, mutants));
  EXPECT_THAT(done, Fails("Z3 says: "));
  // It is only asked of the changes.
  mutants[2] = mutants[1];
  ASSERT_OK_AND_ASSIGN(done, Execute(MUTANTS_PATH, mutants));
  EXPECT_THAT(done, Fails("Z3 says: "));
  std::vector<std::string> compare = Paths({"before", "now", "spec", "out"});
  compare[0] = REPORT_PATH;
  ASSERT_OK_AND_ASSIGN(done, Execute(COMPARE_PATH, compare));
  EXPECT_THAT(done, Fails("Z3 says: "));
}

TEST_F(CommandsTest, APropertyIsOfOneProgram) {
  ASSERT_THAT(WriteStringToFile(In("is_true"), "true g"), IsOk());
  ASSERT_THAT(WriteStringToFile(In("before"),
                                "define i1 @g(i8 %a) {\nentry:\n"
                                "  %b = or i8 %a, 1\n"
                                "  %c = icmp ne i8 %b, 0\n  ret i1 %c\n}\n"),
              IsOk());
  ASSERT_OK_AND_ASSIGN(
      Outcome done, Execute(COMPARE_PATH, Paths({"before", "is_true", "out"})));
  EXPECT_THAT(done.code, 0);
  ASSERT_OK_AND_ASSIGN(std::string report, ReadFileToString(In("out")));
  EXPECT_THAT(report, HasSubstr("same g"));
  ASSERT_OK_AND_ASSIGN(
      done, Execute(COMPARE_PATH, Paths({"before", "now", "is_true", "out"})));
  EXPECT_THAT(done, Fails("`true` is of one program"));
  ASSERT_OK_AND_ASSIGN(
      done, Execute(COMPARE_PATH, Paths({"before", "wrong", "out"})));
  EXPECT_THAT(done, Fails("a word alone"));
  std::vector<std::string> mutants = Paths({"before", "now", "is_true"});
  mutants.insert(mutants.end(), {"g", "1", In("out")});
  ASSERT_OK_AND_ASSIGN(done, Execute(MUTANTS_PATH, mutants));
  EXPECT_THAT(done, Fails("`true` is of one program"));
  mutants.erase(mutants.begin() + 2);
  ASSERT_OK_AND_ASSIGN(done, Execute(MUTANTS_PATH, mutants));
  EXPECT_THAT(done, Fails("--proof=REPORT"));
  ASSERT_THAT(WriteStringToFile(In("report"), report), IsOk());
  auto with_proof = [](std::vector<std::string> arguments) {
    arguments.insert(arguments.begin(), absl::StrCat("--proof=", In("report")));
    return arguments;
  };
  ASSERT_OK_AND_ASSIGN(done, Execute(MUTANTS_PATH, with_proof(mutants)));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(report, ReadFileToString(In("out")));
  EXPECT_THAT(report, AllOf(StartsWith("found 3 of 4\n"),
                            HasSubstr("not found: entry 0: 1 is one more\n")));
  ASSERT_THAT(WriteStringToFile(In("is_false"), "true h"), IsOk());
  for (const auto &[index, name, why] :
       {std::tuple(1, "wrong", "an unknown line"),
        std::tuple(2, "wrong", "a word alone"),
        std::tuple(2, "is_false", "no function g")}) {
    std::vector<std::string> bad = mutants;
    bad[static_cast<size_t>(index)] = In(name);
    ASSERT_OK_AND_ASSIGN(done, Execute(MUTANTS_PATH, with_proof(bad)));
    EXPECT_THAT(done, Fails(why));
  }
}

// Two claims: `is_over` comes to `f`, and `is_below`, which is wrong, does not.
constexpr std::string_view kTwoClaims = R"(
define i8 @f(i8 %a) {
entry:
  %b = or i8 %a, 1
  ret i8 %b
}
define i1 @is_over(i8 %a) {
entry:
  %b = call i8 @f(i8 %a)
  %c = icmp ne i8 %b, 0
  ret i1 %c
}
define i1 @is_below(i8 %a) {
entry:
  %c = icmp ult i8 %a, 200
  ret i1 %c
}
)";

class MutantsOfAProofTest : public CommandsTest {
 protected:
  void SetUp() override {
    ASSERT_THAT(WriteStringToFile(In("program"), kTwoClaims), IsOk());
  }

  // What mutants_main says of `f`, by the proof in the file `report` of the
  // claims `spec`.
  static absl::StatusOr<Outcome> Mutants(std::string_view spec) {
    RETURN_IF_ERROR(WriteStringToFile(In("claims"), spec));
    std::vector<std::string> arguments = Paths({"program", "claims"});
    arguments.insert(arguments.begin(), absl::StrCat("--proof=", In("report")));
    arguments.insert(arguments.end(), {"f", "1", In("out")});
    return Execute(MUTANTS_PATH, arguments);
  }

  // Proves the claims `spec` and writes the report.
  static absl::StatusOr<Outcome> ProveThem(std::string_view spec) {
    RETURN_IF_ERROR(WriteStringToFile(In("claims"), spec));
    return Execute(COMPARE_PATH, Paths({"program", "claims", "report"}));
  }
};

// The changes of a program that is not proven as it is say nothing: any is
// "found".
TEST_F(MutantsOfAProofTest, AProgramThatIsNotProvenHasNoMutants) {
  constexpr std::string_view kBoth = "true is_over\ntrue is_below\n";
  ASSERT_OK_AND_ASSIGN(Outcome done, ProveThem(kBoth));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(done, Mutants(kBoth));
  EXPECT_THAT(done, Fails("the program is not proven as it is"));
}

// A report of fewer claims is of another specification.
TEST_F(MutantsOfAProofTest, AReportHasToHaveEachClaim) {
  ASSERT_OK_AND_ASSIGN(Outcome done, ProveThem("true is_over\n"));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(done, Mutants("true is_over\ntrue is_below\n"));
  EXPECT_THAT(done, Fails("is_below is not proven as it is"));
}

// Each file in turn is missing, then the claim is of no function, and then the
// solver is none.
TEST_F(MutantsOfAProofTest, WhatIsMissingIsAnError) {
  ASSERT_THAT(WriteStringToFile(In("claims"), "true is_over\n"), IsOk());
  ASSERT_THAT(WriteStringToFile(In("no_claim"), "true is_over\ntrue is_none\n"),
              IsOk());
  ASSERT_THAT(WriteStringToFile(In("report"),
                                "same\nsame is_over: 1\nsame is_none: 1\n"),
              IsOk());
  std::vector<std::string> good = {absl::StrCat("--proof=", In("report")),
                                   Z3_PATH,
                                   In("program"),
                                   In("claims"),
                                   "f",
                                   "1",
                                   In("out")};
  // source: the places in `good`.
  constexpr size_t kProgramAt = 2;
  constexpr size_t kClaimsAt = 3;
  for (const auto &[at, word, why] :
       {std::tuple(size_t{0}, absl::StrCat("--proof=", In("none")), "none"),
        std::tuple(kProgramAt, In("none"), "none"),
        std::tuple(kClaimsAt, In("none"), "none"),
        std::tuple(kClaimsAt, In("no_claim"), "is_none"),
        std::tuple(size_t{1}, std::string(REPORT_PATH), "Z3 says: ")}) {
    std::vector<std::string> bad = good;
    bad[at] = word;
    SCOPED_TRACE(absl::StrCat(at, " ", word));
    ASSERT_OK_AND_ASSIGN(Outcome done, Execute(MUTANTS_PATH, bad));
    EXPECT_THAT(done, Fails(why));
  }
  ASSERT_OK_AND_ASSIGN(Outcome done, Execute(MUTANTS_PATH, {}));
  EXPECT_THAT(done, Fails("--proof=REPORT"));
}

// What comes to no change is as the report says, and is not proven again: the
// wrong claim would find each change.
TEST_F(MutantsOfAProofTest, AClaimThatDoesNotComeToTheFunctionIsNotAsked) {
  ASSERT_THAT(WriteStringToFile(In("report"),
                                "same\nsame is_over: 1 places, 1 paths\n"
                                "same is_below: 1 places, 1 paths\n"),
              IsOk());
  ASSERT_OK_AND_ASSIGN(Outcome done, Mutants("true is_over\ntrue is_below\n"));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(std::string found, ReadFileToString(In("out")));
  EXPECT_THAT(found, AllOf(StartsWith("found "),
                           HasSubstr("not found: entry 0: 1 is one more\n")));
}

// `f` with 2 for 1 is still not 0, but even: only the claims `is_odd` find that
// change. The report says which claim is asked first. There are more of them
// than threads, so that the last is not asked of a change that is found.
TEST_F(MutantsOfAProofTest, AChangeIsFoundByAnyClaimInAnyOrder) {
  constexpr int kOddClaims = 8;
  std::string program(kTwoClaims);
  std::string spec = "true is_over\n";
  for (int i = 0; i < kOddClaims; ++i) {
    absl::StrAppend(&program, "define i1 @is_odd", i, R"((i8 %a) {
entry:
  %b = call i8 @f(i8 %a)
  %c = and i8 %b, 1
  %d = icmp eq i8 %c, 1
  ret i1 %d
}
)");
    absl::StrAppend(&spec, "true is_odd", i, "\n");
  }
  ASSERT_THAT(WriteStringToFile(In("program"), program), IsOk());
  for (const auto &[over, odd] : {std::pair(1, 2), std::pair(2, 1)}) {
    SCOPED_TRACE(over);
    std::string report =
        absl::StrCat("same\nsame is_over: 1 places, ", over, " paths\n");
    for (int i = 0; i < kOddClaims; ++i) {
      absl::StrAppend(&report, "same is_odd", i, ": 1 places, ", odd,
                      " paths\n");
    }
    ASSERT_THAT(WriteStringToFile(In("report"), report), IsOk());
    ASSERT_OK_AND_ASSIGN(Outcome done, Mutants(spec));
    EXPECT_EQ(done.code, 0) << done.output;
    EXPECT_THAT(ReadFileToString(In("out")),
                IsOkAndHolds(Not(HasSubstr("not found: entry 0: 1 is "))));
  }
}

// Each change of `f` makes it come to the call, after which it is still true.
TEST_F(MutantsOfAProofTest, AChangeThatTakesMoreForGrantedIsFound) {
  ASSERT_THAT(WriteStringToFile(In("program"), R"(
declare void @abort() #0
define i1 @f() {
entry:
  %right = icmp eq i32 1, 1
  br i1 %right, label %end, label %wrong
wrong:
  call void @abort()
  unreachable
end:
  ret i1 true
}
attributes #0 = { noreturn }
)"),
              IsOk());
  ASSERT_OK_AND_ASSIGN(Outcome done, ProveThem("true f"));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(done, Mutants("true f"));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(std::string report, ReadFileToString(In("out")));
  EXPECT_EQ(report, "found 5 of 5\n");
}

// `f` comes to the call as it is, so a change of the way there takes no more.
TEST_F(MutantsOfAProofTest, AChangeThatTakesTheSameForGrantedIsNotFound) {
  ASSERT_THAT(WriteStringToFile(In("program"), R"(
declare void @abort() #0
define i1 @f(i1 %right) {
entry:
  br i1 %right, label %end, label %wrong
wrong:
  call void @abort()
  unreachable
end:
  ret i1 true
}
attributes #0 = { noreturn }
)"),
              IsOk());
  ASSERT_OK_AND_ASSIGN(Outcome done, ProveThem("true f"));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(done, Mutants("true f"));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(std::string report, ReadFileToString(In("out")));
  EXPECT_EQ(report,
            "found 1 of 2\n"
            "not found: entry 0: the branch goes the other way\n");
}

// A claim that uses memory which a caller gives, by two functions.
constexpr std::string_view kAssumes = R"(
define i32 @_ZNSt3__13getB3tagEPi(ptr %p) {
entry:
  %a = load i32, ptr %p, align 1
  ret i32 %a
}
define i1 @g(ptr %p) {
entry:
  %a = call i32 @_ZNSt3__13getB3tagEPi(ptr %p)
  ret i1 true
}
)";

// The same, where `g` has an atomic of its own.
constexpr std::string_view kAtomic = R"(
define i32 @_ZNSt3__13getB3tagEPi(ptr %p) {
entry:
  %a = load i32, ptr %p, align 4
  ret i32 %a
}
define i1 @g(ptr %p) {
entry:
  %a = call i32 @_ZNSt3__13getB3tagEPi(ptr %p)
  fence seq_cst
  ret i1 true
}
)";

TEST_F(CommandsTest, WhatAPropertyAssumesIsInItsFile) {
  ASSERT_THAT(WriteStringToFile(In("is_true"), "true g"), IsOk());
  ASSERT_THAT(WriteStringToFile(In("assumes"), kAssumes), IsOk());
  ASSERT_THAT(WriteStringToFile(In("atomic"), kAtomic), IsOk());
  auto judge = [](std::string_view program,
                  std::string_view file) -> absl::StatusOr<Outcome> {
    RETURN_IF_ERROR(WriteStringToFile(In("left"), file));
    ASSIGN_OR_RETURN(
        Outcome proven,
        Execute(COMPARE_PATH, Paths({std::string(program), "is_true", "out"})));
    if (proven.code != 0) return proven;
    return Execute(REPORT_PATH, {"property", In("out"), In("left")});
  };
  constexpr std::string_view kFile =
      "# shrink-only: lines\n\nmemory std::get(int*)\n";
  ASSERT_OK_AND_ASSIGN(Outcome done, judge("assumes", kFile));
  EXPECT_EQ(done.code, 0) << done.output;
  // A new assumption, an atomic among them, and a line for none.
  ASSERT_OK_AND_ASSIGN(done, judge("assumes", "# shrink-only: lines\n"));
  EXPECT_THAT(done, Fails("not in the file: memory std::get(int*)\n"));
  ASSERT_OK_AND_ASSIGN(done, judge("atomic", kFile));
  EXPECT_THAT(done, Fails("not in the file: atomic g\n"));
  ASSERT_OK_AND_ASSIGN(done,
                       judge("assumes", absl::StrCat(kFile, "memory g\n")));
  EXPECT_THAT(done, Fails("delete it from the file: memory g\n"));
  // A line twice is one too many.
  ASSERT_OK_AND_ASSIGN(
      done, judge("assumes", absl::StrCat(kFile, "memory std::get(int*)\n")));
  EXPECT_THAT(done, Fails("delete it from the file: memory std::get(int*)\n"));
  ASSERT_OK_AND_ASSIGN(
      done, Execute(REPORT_PATH, {"property", In("out"), In("missing")}));
  EXPECT_THAT(done, Fails("missing"));
  // What is assumed has a pair, which the file can have.
  ASSERT_THAT(WriteStringToFile(In("out"),
                                "same\nassumed: this\nowed: that\n"
                                "pair: memory std::get(int*)\n"
                                "assumed: one\nowed: more\nassumed: most\n"),
              IsOk());
  ASSERT_THAT(WriteStringToFile(In("left"), kFile), IsOk());
  ASSERT_OK_AND_ASSIGN(
      done, Execute(REPORT_PATH, {"property", In("out"), In("left")}));
  EXPECT_THAT(done, Fails("assumed without a pair: this\n"
                          "assumed without a pair: that\nThis is not"));
  // The proof itself has to hold.
  ASSERT_THAT(WriteStringToFile(In("out"), "not proven\n"), IsOk());
  ASSERT_OK_AND_ASSIGN(
      done, Execute(REPORT_PATH, {"property", In("out"), In("left")}));
  EXPECT_THAT(done, Fails("This is not as the test says."));
  ASSERT_OK_AND_ASSIGN(done, Execute(REPORT_PATH, {"property", In("out")}));
  EXPECT_THAT(done, Fails("usage: "));
}

TEST_F(CommandsTest, WhatIsNotProvenOfALibraryIsInItsFile) {
  constexpr std::string_view kReport =
      "proven ns::A()\n  by x: values all\n"
      "assumes ns::B()\n  its proof assumes 2\n  body 1\n"
      "guarantee bedrock::Guarantee<&A>::Allows()\n"
      "in part ns::C() in a.cc\n  body 2\nowed ns::D()\n  body 3\n"
      "  claimed by //x:y\n";
  constexpr std::string_view kMarker = "# shrink-only: body approval=russ\n";
  constexpr std::string_view kRows =
      "ns::B() body=1\nns::C() in a.cc body=2\nns::D() body=3\n";
  std::string right = absl::StrCat(kMarker, "# Why.\n", kRows);
  // `list` is empty if there is none.
  auto judge =
      [&](std::string_view report, std::string_view list,
          std::vector<std::string> more = {}) -> absl::StatusOr<Outcome> {
    RETURN_IF_ERROR(WriteStringToFile(In("report"), report));
    RETURN_IF_ERROR(WriteStringToFile(In("list"), list));
    more.insert(more.begin(), {In("report"), "//x:y_test",
                               list.empty() ? In("none") : In("list")});
    return Execute(PROOF_LIST_PATH, more);
  };
  ASSERT_OK_AND_ASSIGN(Outcome done, judge(kReport, right));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(done, judge("proven ns::A()\n", ""));
  EXPECT_EQ(done.code, 0) << done.output;
  for (std::string_view none :
       {"", "# shrink-only: body approval=russ\n# Why.\n",
        "# shrink-only: body approval=russ\n# Why."}) {
    ASSERT_OK_AND_ASSIGN(done, judge(kReport, none));
    EXPECT_THAT(done, Fails("\nnot in the list: ns::D() body=3\n"));
  }
  // Another body, and one that is proven now.
  std::string old = absl::StrCat(kMarker,
                                 "# Why.\nns::A() body=0\nns::B() body=1\n"
                                 "ns::C() in a.cc body=0\nns::D() body=3\n");
  ASSERT_OK_AND_ASSIGN(done, judge(kReport, old));
  EXPECT_THAT(done, Fails("\nnot in the list: ns::C() in a.cc body=2\n"
                          "proven, changed or gone: ns::A() body=0\n"
                          "proven, changed or gone: ns::C() in a.cc body=0\n"
                          "fix: write the lines of "));
  EXPECT_THAT(done, Fails("\n  bazel run //x:y_test -- --write=\"$PWD\"\n"));
  // Nothing would stop a new line of this one.
  ASSERT_OK_AND_ASSIGN(done, judge(kReport, kRows));
  EXPECT_THAT(done, Fails(" has to begin with: # shrink-only: body "));
  ASSERT_OK_AND_ASSIGN(done, judge("same\n", right));
  EXPECT_THAT(done, Fails("not a line of a list: same"));
  ASSERT_OK_AND_ASSIGN(done, judge("owed a\nowed b\n  body 1\n", right));
  EXPECT_THAT(done, Fails("no body of a"));
  ASSERT_OK_AND_ASSIGN(done, judge("owed a\n  body 1\n  body 2\n", right));
  EXPECT_THAT(done, Fails("one body too many: 2"));
  ASSERT_OK_AND_ASSIGN(done, Execute(PROOF_LIST_PATH, {In("report")}));
  EXPECT_THAT(done, Fails("usage: "));
  ASSERT_OK_AND_ASSIGN(
      done, Execute(PROOF_LIST_PATH, {In("no report"), "//x:y_test", "list"}));
  EXPECT_THAT(done, Fails("no report"));

  // The command that it names.
  ASSERT_THAT(WriteStringToFile(In("list"), old), IsOk());
  ASSERT_THAT(WriteStringToFile(In("report"), kReport), IsOk());
  ASSERT_OK_AND_ASSIGN(
      done,
      Execute(PROOF_LIST_PATH, {In("report"), "//x:y_test", "list",
                                absl::StrCat("--write=", testing::TempDir())}));
  EXPECT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(ReadFileToString(In("list")), IsOkAndHolds(right));
}

TEST_F(CommandsTest, ACutIsWrittenAndProven) {
  ASSERT_THAT(WriteStringToFile(In("is_true"), "true g"), IsOk());
  ASSERT_THAT(WriteStringToFile(In("program"),
                                "define i1 @g() {\nentry:\n  ret i1 true\n}\n"),
              IsOk());
  for (const std::vector<std::string> &claim :
       {std::vector<std::string>{}, std::vector<std::string>{"g"}}) {
    std::vector<std::string> arguments = {In("program"), In("is_true"),
                                          In("cut.ll"), In("cut.txt")};
    arguments.insert(arguments.end(), claim.begin(), claim.end());
    ASSERT_OK_AND_ASSIGN(Outcome done, Execute(CUT_PATH, arguments));
    EXPECT_EQ(done.code, 0) << done.output;
  }
  std::vector<std::string> proof = Paths({"cut.ll", "cut.txt", "out"});
  proof.insert(proof.begin(), {"--cut", "--only=g"});
  ASSERT_OK_AND_ASSIGN(Outcome done, Execute(COMPARE_PATH, proof));
  EXPECT_EQ(done.code, 0) << done.output;
  ASSERT_OK_AND_ASSIGN(std::string report, ReadFileToString(In("out")));
  EXPECT_THAT(report, HasSubstr("same g"));
  ASSERT_OK_AND_ASSIGN(done, Execute(COMPARE_PATH, {"--cut"}));
  EXPECT_THAT(done, Fails("Z3 BEFORE.ll NOW.ll SPEC OUT"));
}

TEST_F(CommandsTest, ACutThatCanNotBeWrittenIsAnError) {
  ASSERT_THAT(WriteStringToFile(In("is_true"), "true g"), IsOk());
  ASSERT_THAT(WriteStringToFile(In("program"),
                                "define i1 @g() {\nentry:\n  ret i1 true\n}\n"),
              IsOk());
  std::vector<std::string> good = {In("program"), In("is_true"), In("cut.ll"),
                                   In("cut.txt")};
  ASSERT_OK_AND_ASSIGN(Outcome done, Execute(CUT_PATH, {"a"}));
  EXPECT_THAT(done, Fails("PROGRAM.ll SPEC OUT.ll OUT.txt"));
  ASSERT_OK_AND_ASSIGN(done, Execute(CUT_PATH, {}));
  EXPECT_THAT(done, Fails("PROGRAM.ll SPEC OUT.ll OUT.txt"));
  for (const auto &[index, name, why] :
       {std::tuple(0, "missing", "missing"),
        std::tuple(1, "missing", "missing"),
        std::tuple(1, "wrong", "a word alone"),
        std::tuple(2, "missing/cut.ll", "missing")}) {
    std::vector<std::string> bad = good;
    bad[static_cast<size_t>(index)] = In(name);
    ASSERT_OK_AND_ASSIGN(done, Execute(CUT_PATH, bad));
    EXPECT_THAT(done, Fails(why));
  }
}

// twins_test.cc reads what it writes of several files.
TEST_F(CommandsTest, ATextIsWrittenOfWhatCanBeRead) {
  ASSERT_OK_AND_ASSIGN(
      Outcome done,
      Execute(TEXT_PATH, {DIS_PATH, LINKED_PATH, In("text"), LINKED_PATH}));
  EXPECT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(ReadFileToString(In("text")),
              IsOkAndHolds(HasSubstr("%struct.kept = type")));
  // And of what is proven of it.
  ASSERT_THAT(WriteStringToFile(In("proven"), "assembly t over cpu x\n"),
              IsOk());
  std::string proven = absl::StrCat("--proven=", In("proven"));
  ASSERT_OK_AND_ASSIGN(done, Execute(TEXT_PATH, {proven, DIS_PATH, LINKED_PATH,
                                                 In("text"), LINKED_PATH}));
  EXPECT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(ReadFileToString(In("text")),
              IsOkAndHolds(HasSubstr("\n; by crux: assembly t over cpu x\n")));
  ASSERT_OK_AND_ASSIGN(
      done, Execute(TEXT_PATH, {"--proven=/missing", DIS_PATH, LINKED_PATH,
                                In("text"), LINKED_PATH}));
  EXPECT_THAT(done, Fails("/missing"));
  ASSERT_OK_AND_ASSIGN(done, Execute(TEXT_PATH, {DIS_PATH, LINKED_PATH,
                                                 In("text"), In("spec")}));
  EXPECT_THAT(done, Fails("spec exited with status 1"));
  ASSERT_OK_AND_ASSIGN(done, Execute(TEXT_PATH, {DIS_PATH, In("spec"),
                                                 In("text"), LINKED_PATH}));
  EXPECT_THAT(done, Fails("spec exited with status 1"));
  ASSERT_OK_AND_ASSIGN(
      done, Execute(TEXT_PATH, {"/missing", LINKED_PATH, In("text"), "a"}));
  EXPECT_THAT(done, Fails("/missing"));
}

// A function and its stand-in, with what each of the two kinds of programs of
// guarantees.h has beside them.
constexpr std::string_view kGuaranteed =
    "define i32 @h(i32 %a) {\nentry:\n  ret i32 7\n}\n"
    "define i32 @s(i32 %a) {\nentry:\n  ret i32 %a\n}\n";
constexpr std::string_view kItsClaims =
    "@_ZN7bedrock8ClaimsOfIXadL_Z1hEEE6kNamesE = constant %n "
    "{ %a { [1 x ptr] [ptr @h] }, ptr @s, ptr @k, ptr @c, ptr @w }\n";
constexpr std::string_view kItsCaller =
    "@_ZN7bedrock10StandInForIXadL_Z1hEEE6kNamesE = constant %n "
    "{ %a { [1 x ptr] [ptr @h] }, ptr @s }\n"
    "define i1 @g() {\nentry:\n  %r = call i32 @h(i32 1)\n"
    "  ret i1 true\n}\n";

TEST_F(CommandsTest, AStandInIsUsedOnlyWithItsProofs) {
  ASSERT_THAT(
      WriteStringToFile(In("claims"), absl::StrCat(kItsClaims, kGuaranteed)),
      IsOk());
  ASSERT_THAT(
      WriteStringToFile(In("caller"), absl::StrCat(kItsCaller, kGuaranteed)),
      IsOk());
  ASSERT_THAT(WriteStringToFile(In("its_spec"), "true g"), IsOk());
  auto run = [](std::string_view command, std::vector<std::string> names) {
    for (std::string &name : names) name = In(name);
    names.insert(names.begin(), std::string(command));
    return Execute(GUARANTEES_PATH, names);
  };
  ASSERT_OK_AND_ASSIGN(Outcome done, run("claims", {"claims", "named"}));
  EXPECT_EQ(done.code, 0) << done.output;
  std::vector<std::string> proofs = {"named"};
  for (std::string_view claim :
       {"KeepsItsGuarantee", "ChangesNoMore", "SetsWhatItChanges"}) {
    std::string spec = absl::StrCat(claim, "_spec");
    std::string report = absl::StrCat(claim, "_report");
    ASSERT_THAT(WriteStringToFile(In(spec), absl::StrCat("true ", claim)),
                IsOk());
    ASSERT_THAT(WriteStringToFile(In(report), absl::StrCat("same\nsame ", claim,
                                                           ": 1 places\n")),
                IsOk());
    proofs.insert(proofs.end(), {spec, report});
  }
  // How each command is called, and where its proofs begin.
  std::vector<std::string> proven = {"caller", "is_proven"};
  std::vector<std::string> use = {"caller", "its_spec", "over", "over_spec"};
  proven.insert(proven.end(), proofs.begin(), proofs.end());
  use.insert(use.end(), proofs.begin(), proofs.end());
  ASSERT_OK_AND_ASSIGN(done, run("proven", proven));
  EXPECT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(ReadFileToString(In("is_proven")),
              IsOkAndHolds("same\nproven h\n"));
  ASSERT_OK_AND_ASSIGN(done, run("use", use));
  EXPECT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(ReadFileToString(In("over")),
              IsOkAndHolds(HasSubstr("call i32 @s(i32 1)")));
  EXPECT_THAT(ReadFileToString(In("over_spec")),
              IsOkAndHolds("true g\nstand_in s of h\n"));

  // Each file in turn, once where there is none and once with what is none.
  std::vector<std::pair<std::string_view, std::vector<std::string>>> calls = {
      {"claims", {"claims", "named_again"}}, {"proven", proven}, {"use", use}};
  for (const auto &[command, names] : calls) {
    for (size_t i = 0; i < names.size(); ++i) {
      SCOPED_TRACE(absl::StrCat(command, " ", i));
      std::vector<std::string> wrong = names;
      wrong[i] = "no_directory/missing";
      ASSERT_OK_AND_ASSIGN(done, run(command, wrong));
      EXPECT_THAT(done, Fails("guarantees: "));
    }
    std::vector<std::string> wrong = names;
    wrong[0] = "wrong";
    ASSERT_OK_AND_ASSIGN(done, run(command, wrong));
    EXPECT_THAT(done, Fails("guarantees: INVALID_ARGUMENT"));
    wrong = names;
    wrong.pop_back();
    ASSERT_OK_AND_ASSIGN(done, run(command, wrong));
    EXPECT_THAT(done,
                Fails(command == "claims" ? "usage: " : "files of proofs"));
    ASSERT_OK_AND_ASSIGN(done, run(command, {"caller"}));
    EXPECT_THAT(done, Fails("usage: "));
  }
  ASSERT_OK_AND_ASSIGN(done, Execute(GUARANTEES_PATH, {}));
  EXPECT_THAT(done, Fails("usage: "));
}

TEST_F(CommandsTest, AListIsWrittenOfWhatIsProven) {
  std::vector<std::pair<std::string_view, std::string_view>> files = {
      {"guarantees", "proved h\n"},
      {"output",
       "[Crux]   Total: 1\n[Crux]   Proved: 1\n[Crux]   Disproved: 0\n"
       "[Crux]   Incomplete: 0\n[Crux]   Unknown: 0\n"
       "[Crux] Overall status: Valid.\nexit 0\n"},
      {"replaced", "x\n"},
      {"functions", "function h()\n  symbol h\nfunction i()\n  symbol i\n"},
      {"claim", "same\nof: i by c: values all, ends yes\n"}};
  for (const auto &[name, text] : files) {
    ASSERT_THAT(WriteStringToFile(In(name), text), IsOk());
  }
  std::vector<std::string> crux = {"crux", In("guarantees"), In("output"),
                                   In("replaced"), In("by_crux")};
  ASSERT_OK_AND_ASSIGN(Outcome done, Execute(GUARANTEES_PATH, crux));
  EXPECT_EQ(done.code, 0) << done.output;
  std::vector<std::string> list = {"list", In("functions"), In("listed"),
                                   In("by_crux"),
                                   absl::StrCat("//x:one=", In("claim"))};
  ASSERT_OK_AND_ASSIGN(done, Execute(GUARANTEES_PATH, list));
  EXPECT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(ReadFileToString(In("listed")),
              IsOkAndHolds("assumes h()\n  its proof assumes 1\n"
                           "owed i()\n  no proven guarantee\n"
                           "  claimed by //x:one, c: values all, ends yes\n"));

  for (const std::vector<std::string> &names : {crux, list}) {
    for (size_t i = 1; i < names.size(); ++i) {
      SCOPED_TRACE(absl::StrCat(names[0], " ", i));
      std::vector<std::string> wrong = names;
      for (std::string_view missing :
           {"no_directory/missing", "//x:one=no_directory/missing"}) {
        wrong[i] = missing;
        ASSERT_OK_AND_ASSIGN(done, Execute(GUARANTEES_PATH, wrong));
        EXPECT_THAT(done, Fails("guarantees: "));
      }
    }
    ASSERT_OK_AND_ASSIGN(done, Execute(GUARANTEES_PATH, {names[0], names[1]}));
    EXPECT_THAT(done, Fails("usage: "));
  }
  // What crux never wrote.
  crux[2] = crux[1];
  ASSERT_OK_AND_ASSIGN(done, Execute(GUARANTEES_PATH, crux));
  EXPECT_THAT(done, Fails("guarantees: "));
}

// Else a caller would rest on a guarantee that nothing proves. The rules give
// the commands what an author wrote, for a property and for a claim of a
// guarantee.
TEST_F(CommandsTest, AnAuthorCannotSayThatAStandInIsProven) {
  constexpr std::string_view kOfAClaim =
      "define i1 @KeepsItsGuarantee() {\nentry:\n  %r = call i32 @s(i32 1)\n"
      "  ret i1 true\n}\n"
      "define i32 @s(i32 %a) {\nentry:\n  ret i32 %a\n}\n";
  ASSERT_THAT(WriteStringToFile(In("program"), kOfAClaim), IsOk());
  ASSERT_THAT(WriteStringToFile(In("says"),
                                "true KeepsItsGuarantee\nstand_in s of h\n"),
              IsOk());
  std::vector<std::string> cut = {In("program"), In("says"), In("cut"),
                                  In("cut_spec")};
  std::vector<std::string> cut_of_claim = cut;
  cut_of_claim.emplace_back("KeepsItsGuarantee");
  std::vector<std::string> proof = {Z3_PATH, In("program"), In("says"),
                                    In("out")};
  std::vector<std::string> mutants = {absl::StrCat("--proof=", In("says")),
                                      Z3_PATH,
                                      In("program"),
                                      In("says"),
                                      "s",
                                      "1",
                                      In("out")};
  using Call = std::pair<std::string, std::vector<std::string>>;
  for (const auto &[command, arguments] :
       {Call(CUT_PATH, cut), Call(CUT_PATH, cut_of_claim),
        Call(COMPARE_PATH, proof), Call(MUTANTS_PATH, mutants)}) {
    SCOPED_TRACE(command);
    ASSERT_OK_AND_ASSIGN(Outcome done, Execute(command, arguments));
    EXPECT_THAT(done, Fails("`stand_in s of h`"));
  }
  // As the rules run them for what guarantees_main wrote.
  cut_of_claim.insert(cut_of_claim.begin(), "--over_guarantees");
  ASSERT_OK_AND_ASSIGN(Outcome done, Execute(CUT_PATH, cut_of_claim));
  EXPECT_EQ(done.code, 0) << done.output;
  proof = Paths({"cut", "cut_spec", "out"});
  proof.insert(proof.begin(), {"--cut", "--over_guarantees"});
  ASSERT_OK_AND_ASSIGN(done, Execute(COMPARE_PATH, proof));
  EXPECT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(ReadFileToString(In("out")),
              IsOkAndHolds(HasSubstr("pair: rests_on h\n")));
}

TEST_F(CommandsTest, WhoStoresIsWritten) {
  constexpr std::string_view kStores =
      "%struct.a = type { i32 }\n"
      "define void @sets(ptr %p) {\nentry:\n"
      "  %m = getelementptr %struct.a, ptr %p, i32 0, i32 0\n"
      "  store i32 1, ptr %m\n  ret void\n}\n";
  ASSERT_THAT(WriteStringToFile(In("stores"), kStores), IsOk());
  ASSERT_THAT(WriteStringToFile(In("who"), "stores struct.a 0 sets\n"), IsOk());
  ASSERT_THAT(WriteStringToFile(In("nobody"), "stores struct.a 0\n"), IsOk());
  ASSERT_OK_AND_ASSIGN(
      Outcome done,
      Execute(WHO_STORES_PATH, {In("stores"), In("who"), In("out")}));
  EXPECT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(ReadFileToString(In("out")),
              IsOkAndHolds("same\nchange: stores struct.a 0 sets: sets: store "
                           "at 0 ones 1 zeros fffffffe\npair: names\n"
                           "pair: objects\n"));
  ASSERT_OK_AND_ASSIGN(
      done, Execute(WHO_STORES_PATH, {In("stores"), In("nobody"), In("out")}));
  EXPECT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(
      ReadFileToString(In("out")),
      IsOkAndHolds(StartsWith(
          "not proven\n  in no line: stores struct.a 0 sets\nchange: ")));
  // That it cannot tell is no answer.
  ASSERT_OK_AND_ASSIGN(
      done, Execute(WHO_STORES_PATH, {In("stores"), In("wrong"), In("out")}));
  EXPECT_THAT(done, Fails("who_stores: "));
  using Names = std::pair<std::string_view, std::string_view>;
  for (const auto &[program, spec] :
       {Names("missing", "who"), Names("stores", "missing")}) {
    ASSERT_OK_AND_ASSIGN(
        done, Execute(WHO_STORES_PATH, {In(program), In(spec), In("out")}));
    EXPECT_THAT(done, Fails("missing"));
  }
}

TEST_F(CommandsTest, AReportSaysWhatAClaimIsOf) {
  constexpr std::string_view kCalls =
      "define i1 @f() {\nentry:\n  %r = call i32 @g(i32 1)\n"
      "  ret i1 true\n}\n"
      "define i32 @g(i32 %a) {\nentry:\n  ret i32 %a\n}\n";
  ASSERT_THAT(WriteStringToFile(In("program"), kCalls), IsOk());
  ASSERT_THAT(WriteStringToFile(In("says"), "true f\nof f g\n"), IsOk());
  ASSERT_OK_AND_ASSIGN(
      Outcome done, Execute(COMPARE_PATH, Paths({"program", "says", "out"})));
  EXPECT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(ReadFileToString(In("out")),
              IsOkAndHolds(HasSubstr("\nof: g by f: values all, ends yes, "
                                     "threads one, asserts off\n")));
}

TEST_F(CommandsTest, TooFewArgumentsAreAnError) {
  ASSERT_OK_AND_ASSIGN(Outcome done, Execute(COMPARE_PATH, {"a"}));
  EXPECT_THAT(done, Fails("Z3 BEFORE.ll NOW.ll SPEC OUT"));
  ASSERT_OK_AND_ASSIGN(done, Execute(COMPARE_PATH, {}));
  EXPECT_THAT(done, Fails("Z3 BEFORE.ll NOW.ll SPEC OUT"));
  ASSERT_OK_AND_ASSIGN(done, Execute(MUTANTS_PATH, {"a"}));
  EXPECT_THAT(done, Fails("Z3 BEFORE.ll NOW.ll SPEC"));
  ASSERT_OK_AND_ASSIGN(done, Execute(TEXT_PATH, {"dis", "linked", "out"}));
  EXPECT_THAT(done, Fails("LLVM_DIS LINKED.bc OUT.ll FILE..."));
  ASSERT_OK_AND_ASSIGN(done, Execute(TEXT_PATH, {}));
  EXPECT_THAT(done, Fails("LLVM_DIS LINKED.bc OUT.ll FILE..."));
  ASSERT_OK_AND_ASSIGN(done, Execute(WHO_STORES_PATH, {"a"}));
  EXPECT_THAT(done, Fails("PROGRAM.ll SPEC OUT"));
  ASSERT_OK_AND_ASSIGN(done, Execute(REPORT_PATH, {"same"}));
  EXPECT_THAT(done, Fails("usage: "));
  ASSERT_OK_AND_ASSIGN(done, Execute(REPORT_PATH, {"same", In("missing")}));
  EXPECT_THAT(done, Fails("missing"));
  ASSERT_OK_AND_ASSIGN(done, Execute(REPORT_PATH, {"other", In("before")}));
  EXPECT_THAT(done, Fails("usage: "));
}

}  // namespace
}  // namespace bedrock
