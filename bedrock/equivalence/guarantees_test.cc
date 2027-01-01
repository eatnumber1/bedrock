// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof: crux cannot run RE2, which reads the programs, as dcfs's proofs of
// its parsers have shown. Not tried again for this.
#include "bedrock/equivalence/guarantees.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <tuple>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "bedrock/equivalence/cut.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::HasSubstr;
using ::testing::Not;

// A function, and the stand-in that its guarantee makes.
constexpr std::string_view kFunction = R"(
define i32 @f(i32 %a) {
entry:
  ret i32 7
}
define i32 @g(i32 %a) {
entry:
  ret i32 %a
}
)";
constexpr std::string_view kClaimsOf =
    "@_ZN7bedrock8ClaimsOfIXadL_Z1fEEE6kNamesE = weak_odr constant %n "
    "{ ptr @f, ptr @g, ptr @\"k c\", ptr @n, ptr @s, ptr @a }, align 8\n"
    "define i1 @\"k c\"() {\nentry:\n  call i32 @f(i32 1)\n  ret i1 true\n}\n"
    "define i1 @n() {\nentry:\n  call i32 @f(i32 2)\n  ret i1 true\n}\n"
    "define i1 @s() {\nentry:\n  call i32 @f(i32 3)\n  ret i1 true\n}\n"
    "define i1 @a() {\nentry:\n  call i32 @f(i32 4)\n  ret i1 false\n}\n";
constexpr std::string_view kStandInFor =
    "@_ZN7bedrock10StandInForIXadL_Z1fEEE6kNamesE = weak_odr constant %n "
    "{ ptr @f, ptr @g }, align 8\n";
constexpr std::string_view kCaller =
    "define i1 @caller() {\nentry:\n  %r = call i32 @f(i32 1)\n"
    "  ret i1 true\n}\n";

std::string Caller() { return absl::StrCat(kStandInFor, kFunction, kCaller); }

// What is said of a claim that there is a case against.
std::string CaseAgainst(std::string_view claim) {
  return absl::StrCat("not proven\nnot proven ", claim,
                      ": 1 places, 1 paths\n  ", claim,
                      "/entry: the results differ: 1 and 0\n");
}

// A proof of `function`, where each claim is as it has to be.
ProofOfGuarantee Proven(std::string_view function = kFunction) {
  absl::StatusOr<std::string> program =
      NameClaims(absl::StrCat(kClaimsOf, function));
  EXPECT_THAT(program, absl_testing::IsOk());
  ProofOfGuarantee proof;
  if (program.ok()) proof.program = *program;
  for (size_t i = 0; i < kClaims.size(); ++i) {
    std::string_view claim = kClaims.at(i);
    proof.claims.at(i) = {
        .spec = absl::StrCat(
            "true ", claim, "\n",
            claim == kDisproved ? "from_entry NeverAnswers\n" : ""),
        .report = claim == kDisproved ? CaseAgainst(claim)
                                      : absl::StrCat("same\nsame ", claim,
                                                     ": 1 places, 1 paths\n")};
  }
  return proof;
}

absl::StatusOr<Cut> Use(const ProofOfGuarantee &proof) {
  return UseGuarantees(Caller(), "true caller", {{proof}});
}

TEST(NameClaimsTest, EachHasThePlainNameWhereverItIs) {
  EXPECT_THAT(
      NameClaims(absl::StrCat(kClaimsOf, kFunction)),
      IsOkAndHolds(
          AllOf(HasSubstr("{ ptr @f, ptr @g, ptr @KeepsItsGuarantee, "
                          "ptr @ChangesNoMore, ptr @SetsWhatItChanges, "
                          "ptr @NeverAnswers }"),
                HasSubstr("define i1 @KeepsItsGuarantee()"),
                HasSubstr("define i1 @ChangesNoMore()"),
                HasSubstr("define i1 @SetsWhatItChanges()"),
                HasSubstr("define i1 @NeverAnswers()"), HasSubstr(kFunction))));
}

TEST(NameClaimsTest, ItIsOfOneFunction) {
  EXPECT_THAT(NameClaims(kFunction),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("no ClaimsOf in the program")));
  EXPECT_THAT(NameClaims(absl::StrCat(kClaimsOf, kClaimsOf)),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("more than one ClaimsOf")));
}

// Else the specification would be of that one.
TEST(NameClaimsTest, NoOtherFunctionHasTheNameOfAClaim) {
  EXPECT_THAT(NameClaims(absl::StrCat(kClaimsOf, kFunction,
                                      "declare void @ChangesNoMore()\n")),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("is of a claim: ChangesNoMore")));
}

TEST(UseGuaranteesTest, TheCallerCallsTheStandIn) {
  absl::StatusOr<Cut> over = Use(Proven());
  ASSERT_THAT(over, absl_testing::IsOk());
  EXPECT_EQ(over->spec, "true caller\nstand_in g of f\n");
  EXPECT_THAT(over->program,
              AllOf(HasSubstr("%r = call i32 @g(i32 1)"),
                    Not(HasSubstr("StandInFor")), HasSubstr(kFunction)));
}

TEST(UseGuaranteesTest, AProofOfAnotherVersionIsNone) {
  std::string other =
      absl::StrReplaceAll(kFunction, {{"ret i32 7", "ret i32 8"}});
  EXPECT_THAT(Use(Proven(other)),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("the proof of f is of another function")));
  // A guarantee that has changed since.
  other = absl::StrReplaceAll(kFunction, {{"ret i32 %a", "ret i32 0"}});
  EXPECT_THAT(Use(Proven(other)),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("the proof of f is of another guarantee")));
}

// As the name of a version of a symbol is.
TEST(UseGuaranteesTest, AFunctionMayHaveANameInQuotes) {
  auto quoted = [](std::string_view text) {
    return absl::StrReplaceAll(text, {{"@f", "@\"f@1\""}});
  };
  ProofOfGuarantee proof = Proven();
  proof.program = quoted(proof.program);
  absl::StatusOr<Cut> over =
      UseGuarantees(quoted(Caller()), "true caller", {{proof}});
  ASSERT_THAT(over, absl_testing::IsOk());
  EXPECT_EQ(over->spec, "true caller\nstand_in g of f@1\n");
}

// What is given to UseGuarantees, and what of it is refused.
struct Refused {
  std::string caller = Caller();
  ProofOfGuarantee proof = Proven();
  std::string_view why;
};

TEST(UseGuaranteesTest, WhatItCannotReadIsNoProof) {
  Refused other_stand_in = {.why = "the proof of f is of another guarantee"};
  other_stand_in.proof.program =
      absl::StrReplaceAll(other_stand_in.proof.program, {{"@g", "@h"}});
  Refused no_claims = {.why = "no ClaimsOf in the program"};
  no_claims.proof.program = kFunction;
  Refused no_spec = {.why = "an unknown line of the specification"};
  no_spec.proof.claims[2].spec = "what f\n";
  Refused no_function = {.caller = absl::StrCat(kStandInFor, kCaller),
                         .why = "no function f"};
  Refused no_names = {.why = "1 StandInFor, of which 0"};
  no_names.caller = absl::StrCat(
      "@_ZN7bedrock10StandInForIXadL_Z1fEEE6kNamesE = constant %n undef\n",
      kFunction, kCaller);
  Refused no_call = {.caller = absl::StrCat(kStandInFor, kFunction),
                     .why = "does not use: @f"};
  for (const Refused &refused :
       {other_stand_in, no_claims, no_spec, no_function, no_names, no_call}) {
    EXPECT_THAT(
        UseGuarantees(refused.caller, "true caller", {{refused.proof}}),
        StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr(refused.why)));
  }
}

TEST(UseGuaranteesTest, EachClaimIsProven) {
  for (size_t i = 0; i < kClaims.size() - 1; ++i) {
    ProofOfGuarantee proof = Proven();
    proof.claims.at(i).report =
        absl::StrCat("not proven\nnot proven ", kClaims.at(i), ": 1 places\n");
    EXPECT_THAT(Use(proof),
                StatusIs(absl::StatusCode::kInvalidArgument,
                         HasSubstr(absl::StrCat(kClaims.at(i),
                                                " of f is not proven"))));
    // A report of another claim.
    proof.claims.at(i).report =
        Proven().claims.at((i + 1) % (kClaims.size() - 1)).report;
    EXPECT_THAT(Use(proof),
                StatusIs(absl::StatusCode::kInvalidArgument,
                         HasSubstr(absl::StrCat(kClaims.at(i),
                                                " of f is not proven"))));
  }
}

// Else it may be of nothing: no call is as the guarantee requires, or none
// comes back.
TEST(UseGuaranteesTest, OneCallComesBack) {
  for (std::string_view report :
       {// As of `Requires` that is never true.
        "same\nsame NeverAnswers: 1 places, 1 paths\n",
        "not proven\nnot proven NeverAnswers: 1 places, 1 paths\n"
        "  NeverAnswers/entry: the results differ: 1 and 0 (the solver has no "
        "answer)\n",
        "not proven\nnot proven NeverAnswers: 1 places, 1 paths\n"
        "  NeverAnswers/entry: may be undefined: a load\n",
        // Of another claim.
        "not proven\nnot proven ChangesNoMore: 1 places, 1 paths\n"
        "  ChangesNoMore/entry: the results differ: 1 and 0\n"}) {
    ProofOfGuarantee proof = Proven();
    proof.claims.back().report = report;
    EXPECT_THAT(Use(proof),
                StatusIs(absl::StatusCode::kInvalidArgument,
                         HasSubstr("nothing shows that f ever answers a call")))
        << report;
  }
}

// Of the claim that is disproved there is no list. So what it takes for granted
// has to be in that of another.
TEST(UseGuaranteesTest, TheCaseTakesForGrantedWhatTheProofsDo) {
  ProofOfGuarantee proof = Proven();
  absl::StrAppend(&proof.claims[0].report, "pair: memory f\nassumed: a\n");
  absl::StrAppend(&proof.claims.back().report, "pair: memory f\nassumed: a\n");
  EXPECT_THAT(Use(proof), absl_testing::IsOk());
  absl::StrAppend(&proof.claims.back().report, "pair: memory h\nassumed: a\n");
  EXPECT_THAT(Use(proof),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("NeverAnswers of f takes for granted what no "
                                 "list has: `memory h`")));
}

// From where a loop begins, a way comes back that no call may take
// (FromEntryTest in property_unit_test.cc).
TEST(UseGuaranteesTest, TheCaseBeginsWhereACallDoes) {
  ProofOfGuarantee proof = Proven();
  proof.claims.back().spec = "true NeverAnswers\nholds f p loop\n";
  EXPECT_THAT(Use(proof), StatusIs(absl::StatusCode::kInvalidArgument,
                                   HasSubstr("may begin in a loop")));
}

// What its callers would not know of.
TEST(UseGuaranteesTest, AProofTakesNothingForGranted) {
  for (std::string_view line :
       {"requires ChangesNoMore p", "trusted h", "stand_in h",
        "case ChangesNoMore 0 1", "field struct.a 1 range 0 9",
        "allocator struct.a 1 0", "releaser struct.a 1"}) {
    ProofOfGuarantee proof = Proven();
    absl::StrAppend(&proof.claims.at(1).spec, line, "\n");
    EXPECT_THAT(Use(proof),
                StatusIs(absl::StatusCode::kInvalidArgument,
                         HasSubstr("ChangesNoMore of f is proven of less than "
                                   "the guarantee says")))
        << line;
  }
  // That of another guarantee is proven too.
  ProofOfGuarantee proof = Proven();
  absl::StrAppend(&proof.claims.at(1).spec, "stand_in h of i\n");
  EXPECT_THAT(Use(proof), absl_testing::IsOk());
}

// The report says what no caller is asked for, such as of a call outside, which
// might free memory. What is left to prove in the function stays in its file.
TEST(UseGuaranteesTest, AProofSaysWhatACallerWouldOwe) {
  for (std::string_view pair :
       {"outside h", "pointer f", "given ChangesNoMore", "other f", "new f"}) {
    ProofOfGuarantee proof = Proven();
    absl::StrAppend(&proof.claims.at(1).report, "pair: ", pair, "\n");
    EXPECT_THAT(
        Use(proof),
        StatusIs(absl::StatusCode::kInvalidArgument,
                 HasSubstr(absl::StrCat("ChangesNoMore of f is proven of less "
                                        "than the guarantee says: `",
                                        pair, "`"))));
  }
  for (std::string_view pair : {"memory f", "unset_or_null f", "alignment f",
                                "call f", "product f", "rests_on h"}) {
    ProofOfGuarantee proof = Proven();
    absl::StrAppend(&proof.claims.at(1).report, "pair: ", pair, "\n");
    EXPECT_THAT(Use(proof), absl_testing::IsOk()) << pair;
  }
}

TEST(UseGuaranteesTest, AnAuthorCannotSayThatAStandInIsProven) {
  EXPECT_THAT(
      UseGuarantees(Caller(), "true caller\nstand_in g of h", {{Proven()}}),
      StatusIs(absl::StatusCode::kInvalidArgument,
               HasSubstr("`stand_in g of h` says that a guarantee is proven")));
}

TEST(UseGuaranteesTest, EachStandInHasAProofAndEachProofAStandIn) {
  EXPECT_THAT(UseGuarantees(Caller(), "true caller", {}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("no proof of the guarantee of f")));
  EXPECT_THAT(UseGuarantees(absl::StrCat(kFunction, kCaller), "true caller",
                            {{Proven()}}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("1 proofs of guarantees, and 0 stand-ins")));
}

// A library and its stand-ins, which are what the proofs have to be of.
TEST(ProvenInTest, EachFunctionHasAProofOfWhatIsThere) {
  std::string library = absl::StrCat(kStandInFor, kFunction);
  EXPECT_THAT(ProvenIn(library, {{Proven()}}),
              IsOkAndHolds("same\nproven f\n"));
  // What the proof of what the function returns goes into.
  ProofOfGuarantee proof = Proven();
  absl::StrAppend(&proof.claims[0].report, "of: g by ", kClaims[0],
                  ": values some, ends yes\n");
  absl::StrAppend(&proof.claims[1].report, "of: h by ", kClaims[1],
                  ": values all, ends yes\n");
  EXPECT_THAT(ProvenIn(library, {{proof}}),
              IsOkAndHolds("same\nproven f\n"
                           "  goes into g: values some, ends yes\n"));
  EXPECT_THAT(ProvenIn(library, {}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("no proof of the guarantee of f")));
  for (auto [what, was, is] :
       {std::tuple("function", "ret i32 7", "ret i32 999"),
        std::tuple("guarantee", "ret i32 %a", "ret i32 0")}) {
    std::string other = absl::StrReplaceAll(kFunction, {{was, is}});
    EXPECT_THAT(ProvenIn(library, {{Proven(other)}}),
                StatusIs(absl::StatusCode::kInvalidArgument,
                         HasSubstr(absl::StrCat("the proof of f is of another ",
                                                what))));
  }
}

// Who uses the stand-in rests on it.
TEST(ProvenInTest, WhatIsLeftToProveIsHandedOn) {
  ProofOfGuarantee proof = Proven();
  absl::StrAppend(&proof.claims[0].report, "pair: memory f\nassumed: a\n");
  absl::StrAppend(&proof.claims[1].report,
                  "pair: call f\nassumed: b\npair: memory f\nassumed: a\n");
  EXPECT_THAT(
      ProvenIn(absl::StrCat(kStandInFor, kFunction), {{proof}}),
      IsOkAndHolds(
          "same\nproven f\n  assumes 2\n  left: call f\n  left: memory f\n"));
}

TEST(ProvenByCruxTest, WhatIsReplacedIsAssumed) {
  constexpr std::string_view kProof =
      "[Crux]   Total: 2\n[Crux]   Proved: 2\n[Crux]   Disproved: 0\n"
      "[Crux]   Incomplete: 0\n[Crux]   Unknown: 0\n"
      "[Crux] Overall status: Valid.\nexit 0\n";
  constexpr std::string_view kList = "proved f\nproved g\nno guarantee h\n";
  EXPECT_THAT(ProvenByCrux(kList, kProof, ""),
              IsOkAndHolds("same\nproven f\nproven g\n"));
  EXPECT_THAT(
      ProvenByCrux(absl::StrCat(kList, "global v\n"), kProof, "x\ny\n"),
      IsOkAndHolds("same\nproven f\n  assumes 3\nproven g\n  assumes 3\n"));
  std::string disproved =
      absl::StrReplaceAll(kProof, {{"Proved: 2", "Proved: 1"}});
  EXPECT_THAT(ProvenByCrux(kList, disproved, ""),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("crux has not proven the guarantees")));
}

}  // namespace
}  // namespace bedrock
