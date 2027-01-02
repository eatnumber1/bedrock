// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof was tried, for the reasons in equivalence_test.cc: the subject
// reads text into maps of strings. That a cut has the verdict of the whole is
// shown by the last test for one claim.
#include "bedrock/equivalence/cut.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/property.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/equivalence/twins.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::StatusIs;
using ::testing::Contains;
using ::testing::HasSubstr;
using ::testing::Not;
using ::testing::StartsWith;

// `Claim` calls `callee`, which reads a variable with a number in its name and
// calls `log`, which is trusted. `Other` is a claim of its own.
constexpr std::string_view kBody = R"ll(
source_filename = "llvm-link"
target triple = "x86_64-unknown-linux-gnu"
$pair = comdat any
@.str = private constant [1 x i8] zeroinitializer
@a_b$c-d = private constant i32 0
@pub = constant i32 0
%struct.pair.3 = type { i32, i32 }
@.str.7 = private unnamed_addr constant [2 x i8] c";\00", align 1

; Function Attrs: nounwind
define dso_local zeroext i1 @Claim(i32 noundef %x) #4 {
entry:
  %p = alloca %struct.pair.3, align 4
  %call = call i32 @callee(i32 %x) #4, !srcloc !9
  %cmp = icmp eq i32 %call, 1   ; preds = %entry
  ret i1 %cmp, !dbg !here
}

define internal i32 @callee(i32 noundef %x) #4 {
entry:
  %s = load i8, ptr @.str.7, align 1, !range !8
  %g = call i32 @log(i32 %x)
  %c = load i32, ptr @.count.4
  %z = load i32, ptr @0
  %t = load i32, ptr @twin
  %v = load i32, ptr @.x5
  %r = call %struct.pair.3 @pair()
  %u = load i8, ptr @.str
  %w = load i32, ptr @a_b$c-d
  %q = load i32, ptr @pub
  ret i32 1
}

define dso_local i32 @log(i32 noundef %x) #4 {
entry:
  %y = call i32 @deep(i32 %x)
  ret i32 %y
}

declare i32 @deep(i32)

define %struct.pair.3 @pair() #4 {
entry:
  ret %struct.pair.3 zeroinitializer
}

define dso_local zeroext i1 @Other() #4 {
entry:
  %a = call i32 @unused_log()
  ret i1 true
}

declare i32 @unused_log()

%struct.far.2 = type { i32 }
@.count.4 = internal global i32 0
@0 = private constant i32 0
@twin = internal alias i32, ptr @.count.4
@.x5 = private constant i32 0

define dso_local zeroext i1 @Any(i32 %x, i32 %got) #4 {
entry:
  ret i1 true
}

define dso_local zeroext i1 @Fine() #4 {
entry:
  ret i1 true
}

attributes #4 = { nounwind "a"="b" }
!llvm.ident = !{!0}
!0 = !{!"clang"}
!8 = !{i8 0, i8 2}
!9 = !{i64 100}
)ll";

constexpr std::string_view kSpec = R"(# A comment.
true Claim
true Other
requires Other Fine
trusted log Any
trusted unused_log
changes_nothing unused_log
keeps_none unused_log
)";

std::string Program() { return std::string(kBody); }

// `program` with `from` replaced by `to`.
std::string With(std::string program, std::string_view from,
                 std::string_view to) {
  size_t at = program.find(from);
  EXPECT_NE(at, std::string::npos) << from;
  return program.replace(at, from.size(), to);
}

TEST(CutTest, HasWhatTheClaimComesToAlone) {
  ASSERT_OK_AND_ASSIGN(Cut cut, CutOf(Program(), kSpec, "Claim"));
  EXPECT_THAT(cut.program, HasSubstr("declare dso_local i32 @log("));
  EXPECT_THAT(cut.program, HasSubstr("@Any("));
  EXPECT_THAT(cut.program, Not(HasSubstr("deep")));
  EXPECT_THAT(cut.program, Not(HasSubstr("@Other")));
  EXPECT_THAT(cut.program, Not(HasSubstr("srcloc")));
  EXPECT_EQ(cut.spec,
            "true Claim\ntrusted log Any\ntrusted unused_log\n"
            "changes_nothing unused_log\nkeeps_none unused_log\n");
  // Without a claim, what all claims come to, and the specification as it is.
  ASSERT_OK_AND_ASSIGN(Cut all, CutOf(Program(), kSpec, std::nullopt));
  EXPECT_THAT(all.program, HasSubstr("@Other("));
  EXPECT_EQ(all.spec,
            "true Claim\ntrue Other\nrequires Other Fine\ntrusted log Any\n"
            "trusted unused_log\nchanges_nothing unused_log\n"
            "keeps_none unused_log\n");
  // A field may be cleared with a struct that nothing of the claim names.
  std::string program =
      absl::StrCat("%struct.lone = type { i32 }\n", Program(),
                   "\n; twin \"struct.lone\" \"struct.lost\"\n");
  for (std::string_view line :
       {"field struct.far.2 0", "new_member struct.far.2 0",
        "allocator struct.far.2 0 0", "releaser struct.far.2 0",
        "differs Claim struct.far.2 0", "field \"struct.a<b c>\" 0"}) {
    ASSERT_OK_AND_ASSIGN(
        Cut apart,
        CutOf(program, absl::StrCat("true Claim\n", line, "\n"), "Claim"));
    EXPECT_THAT(apart.program, HasSubstr("%struct.lone =")) << line;
    EXPECT_THAT(apart.program, HasSubstr("%struct.pair.3 =")) << line;
    EXPECT_THAT(apart.program, HasSubstr("; twin \"struct.lone\"")) << line;
    EXPECT_TRUE(NamesMayBeLost(apart.program)) << line;
    ASSERT_OK_AND_ASSIGN(
        apart, CutOf(absl::StrCat(program, kNamesWereRead),
                     absl::StrCat("true Claim\n", line, "\n"), "Claim"));
    EXPECT_FALSE(NamesMayBeLost(apart.program)) << line;
    EXPECT_THAT(apart.spec, HasSubstr(line)) << line;
  }
}

// Code elsewhere moves the numbers of attribute groups, strings and metadata,
// and may give a struct the name of another with the same members.
TEST(CutTest, IsTheSameWithUnrelatedCodeAddedOrRemoved) {
  std::string more =
      With(Program(), "; Function Attrs: nounwind\n",
           "@.str.1 = private constant [1 x i8] zeroinitializer\n"
           "define i32 @unrelated() #1 {\nentry:\n"
           "  %s = load i8, ptr @.str.1, !range !1\n"
           "  ret i32 0\n}\n"
           "attributes #1 = { noreturn }\n!1 = !{i8 1, i8 2}\n");
  using Renamed = std::pair<std::string_view, std::string_view>;
  for (auto [from, to] :
       {Renamed("#4", "#12"), Renamed("!8", "!30"), Renamed(".str.7", ".str.9"),
        Renamed("%struct.pair.3", "%\"struct.a::twin\"")}) {
    for (size_t at = more.find(from); at != std::string::npos;
         at = more.find(from, at + 1)) {
      more.replace(at, from.size(), to);
    }
  }
  ASSERT_OK_AND_ASSIGN(Cut before, CutOf(Program(), kSpec, "Claim"));
  ASSERT_OK_AND_ASSIGN(Cut after, CutOf(more, kSpec, "Claim"));
  EXPECT_EQ(before.program, after.program);
  EXPECT_EQ(before.spec, after.spec);
  ASSERT_OK_AND_ASSIGN(
      Cut changed,
      CutOf(With(Program(), "ret i32 1", "ret i32 2"), kSpec, "Claim"));
  EXPECT_NE(before.program, changed.program);
}

// Of C++: `a::log` has two, and the claim comes to one of them.
constexpr std::string_view kNamed = R"ll(
define i1 @_ZN1a5ClaimEv() {
entry:
  %x = call i32 @_ZN1a3logEi(i32 1)
  %y = call i32 @_ZN1a3twoEii(i32 1, i32 2)
  ret i1 true
}
declare i32 @_ZN1a3logEi(i32)
declare i32 @_ZN1a3twoEii(i32, i32)
define i1 @_ZN1a5OtherEv() {
entry:
  %x = call i32 @_ZN1a3logEl(i64 1)
  ret i1 true
}
declare i32 @_ZN1a3logEl(i64)
)ll";

// A `never` function has to be in the program that is proven, and the
// predicates of a line about what is reached come with it. A name of C++ is
// written as its symbol.
TEST(CutTest, HasWhatTheLinesAboutItName) {
  ASSERT_OK_AND_ASSIGN(Cut cut,
                       CutOf(Program(),
                             "true Claim\nnever deep\nnever gone\n"
                             "holds callee Any entry\nholds Other Fine entry\n",
                             "Claim"));
  EXPECT_THAT(cut.program, HasSubstr("@deep("));
  EXPECT_THAT(cut.program, HasSubstr("@Any("));
  EXPECT_THAT(cut.program, Not(HasSubstr("@Fine(")));
  EXPECT_EQ(cut.spec,
            "true Claim\nnever deep\nnever gone\nholds callee Any entry\n");
  // Another claim comes to a stand-in that this one does not.
  ASSERT_OK_AND_ASSIGN(
      cut, CutOf(Program(),
                 "true Claim\ntrue Other\nstand_in callee\nstand_in Other\n",
                 "Claim"));
  EXPECT_EQ(cut.spec, "true Claim\nstand_in callee\n");
  ASSERT_OK_AND_ASSIGN(cut, CutOf(Program(),
                                  "true Claim\ntrue Other\nfrom_entry Claim\n"
                                  "from_entry Other\n",
                                  "Claim"));
  EXPECT_EQ(cut.spec, "true Claim\nfrom_entry Claim\n");
  ASSERT_OK_AND_ASSIGN(
      cut, CutOf(Program(),
                 "true Claim\ntrue Other\nright free\nstand_in callee\n"
                 "stand_in Other\ntakes_none callee free\n"
                 "takes_none Other free\ntrusted log\n"
                 "takes_none log free\n",
                 "Claim"));
  EXPECT_THAT(cut.spec, HasSubstr("\ntakes_none callee free\n"));
  EXPECT_THAT(cut.spec, HasSubstr("\ntakes_none log free\n"));
  EXPECT_THAT(cut.spec, Not(HasSubstr("takes_none Other")));
  // Nothing names what stands in for assembly.
  ASSERT_OK_AND_ASSIGN(
      cut, CutOf(absl::StrCat(Program(),
                              "\ndefine void @bedrock_assembly_t() {\n}\n"
                              "define void @bedrock_stand_in_t() {\n}\n"),
                 "true Claim\nassembly t\n", "Claim"));
  EXPECT_THAT(cut.program, HasSubstr("@bedrock_assembly_t("));
  EXPECT_THAT(cut.program, HasSubstr("@bedrock_stand_in_t("));
  EXPECT_EQ(cut.spec, "true Claim\nassembly t\n");
  constexpr std::string_view kProven =
      "\n; by crux: assembly s over cpu x\n; by crux: assembly t over cpu x\n";
  ASSERT_OK_AND_ASSIGN(
      cut, CutOf(absl::StrCat(Program(), kProven), "true Claim\n", "Claim"));
  EXPECT_THAT(cut.program, HasSubstr(kProven));
  ASSERT_OK_AND_ASSIGN(Cut passed,
                       CutOf(Program(),
                             "true Claim\nright free\nright end\ntrusted log\n"
                             "uses end log 0\npasses free log 0 unless Fine\n",
                             "Claim"));
  EXPECT_THAT(passed.program, HasSubstr("@Fine("));
  EXPECT_THAT(passed.spec, HasSubstr("passes free log 0 unless Fine\n"));
  ASSERT_OK_AND_ASSIGN(
      Cut named, CutOf(kNamed,
                       "true a::Claim\ntrue a::Other\n"
                       "trusted a::log(int)  # one of two\n"
                       "trusted a::log(long)\ntrusted \"a::two(int, int)\"\n",
                       "_ZN1a5ClaimEv"));
  EXPECT_THAT(named.program, Not(HasSubstr("_ZN1a3logEl")));
  EXPECT_EQ(named.spec,
            "true _ZN1a5ClaimEv\ntrusted _ZN1a3logEi\n"
            "trusted _ZN1a3logEl\ntrusted _ZN1a3twoEii\n");
}

TEST(CutTest, RefusesWhatItWouldLose) {
  struct Refused {
    std::string program;
    std::string spec;
    std::string_view why;
    std::string_view claim = "Claim";
  };
  std::string fine(kSpec);
  for (const Refused &refused : {
           Refused{.program = With(Program(), "@deep(i32)", "@deeper(i32)"),
                   .spec = "true log\n",
                   .why = "nothing is named @deep",
                   .claim = "log"},
           Refused{.program = With(Program(), "!8 = !{i8 0, i8 2}\n", ""),
                   .spec = fine,
                   .why = "nothing is named !8"},
           // `a::log` has two in the whole program, and one in the cut.
           Refused{.program = std::string(kNamed),
                   .spec = "true a::Claim\ntrusted a::log\n",
                   .why = "ambiguous function a::log",
                   .claim = "_ZN1a5ClaimEv"},
           Refused{.program = Program(),
                   .spec = "frob Claim\n",
                   .why = "an unknown line of the specification"},
           Refused{.program = Program(),
                   .spec = "true Claim\nholds gone Fine for.cond\n",
                   .why = "no function gone"},
           Refused{.program = Program(),
                   .spec = "true Claim\nrequires Claim Gone\n",
                   .why = "no function Gone"},
           Refused{.program = Program(),
                   .spec = "true Claim\ntrusted Other\n",
                   .why = "no proof comes to Other"},
           Refused{.program = Program(),
                   .spec = "true Claim\nstand_in Other\n",
                   .why = "no proof comes to the stand-in Other"},
           Refused{.program = Program(),
                   .spec = fine,
                   .why = "no `true` line has Missing",
                   .claim = "Missing"},
           Refused{
               .program = Program(), .spec = "true\n", .why = "a word alone"},
           Refused{.program = "module asm @x\n",
                   .spec = fine,
                   .why = "an unknown line"},
           Refused{.program = "@x = private constant c\"no end\n",
                   .spec = fine,
                   .why = "no function"},
           Refused{
               .program = "define i32 @f() {\n", .spec = fine, .why = "no end"},
           Refused{.program = "declare i32 @f()\ndeclare i32 @f()\n",
                   .spec = fine,
                   .why = "two of @f"},
           Refused{.program = "%0 = type { i32 }\n",
                   .spec = fine,
                   .why = "a type without a name"},
       }) {
    EXPECT_THAT(CutOf(refused.program, refused.spec, refused.claim),
                StatusIs(testing::_, HasSubstr(refused.why)))
        << refused.why;
  }
}

// It has no name that a proof comes to, and the proof has to say that it is
// there.
TEST(CutTest, KeepsTheAssemblyOfTheFile) {
  constexpr std::string_view kOne = "module asm \"a: ret ; b\"\n";
  constexpr std::string_view kLines =
      "module asm(target_cpu: \"x86-64\")\n    \"a: ret\"\n    \"b: ret\"\n";
  for (std::string_view assembly : {kOne, kLines}) {
    ASSERT_OK_AND_ASSIGN(
        Cut cut, CutOf(absl::StrCat(assembly, Program()), kSpec, "Claim"));
    EXPECT_THAT(cut.program, StartsWith(assembly));
    ASSERT_OK_AND_ASSIGN(Cut without, CutOf(Program(), kSpec, "Claim"));
    EXPECT_EQ(cut.program, absl::StrCat(assembly, without.program));
  }
}

// `unused_log` is trusted, and the claim never comes to it: the cut does not
// have it, and the report assumes it all the same.
TEST(CutTest, IsProvenWithWhatTheWholeProgramAssumes) {
  ASSERT_OK_AND_ASSIGN(Cut cut, CutOf(Program(), kSpec, "Claim"));
  Solver solver(Z3_PATH);
  auto prove = [&](std::string_view program, std::string_view spec,
                   bool of_a_cut) {
    return Prove(program, *ParseSpec(spec), solver,
                 {.only = "Claim", .of_a_cut = of_a_cut});
  };
  ASSERT_OK_AND_ASSIGN(Report whole, prove(Program(), kSpec, false));
  ASSERT_OK_AND_ASSIGN(Report of_cut, prove(cut.program, cut.spec, true));
  EXPECT_EQ(whole.same(), of_cut.same());
  EXPECT_EQ(whole.assumptions, of_cut.assumptions);
  EXPECT_THAT(whole.pairs(), Contains("trusted unused_log"));
  EXPECT_THAT(prove(cut.program, cut.spec, false),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("no proof comes to unused_log")));
}

// What the lines say of its parameters is checked with the whole program.
TEST(CutTest, IsProvenWithLinesAboutParametersThatItLacks) {
  ASSERT_OK_AND_ASSIGN(Cut cut, CutOf(Program(), kSpec, "Claim"));
  std::string spec = absl::StrCat(
      With(cut.spec, "changes_nothing unused_log", "changes_only unused_log 0"),
      "right free\nuses free unused_log 0\n");
  Solver solver(Z3_PATH);
  ASSERT_OK_AND_ASSIGN(Spec parsed, ParseSpec(spec));
  ASSERT_OK_AND_ASSIGN(
      Report report,
      Prove(cut.program, parsed, solver, {.only = "Claim", .of_a_cut = true}));
  EXPECT_THAT(report.pairs(), Contains("uses unused_log free"));
}

}  // namespace
}  // namespace bedrock
