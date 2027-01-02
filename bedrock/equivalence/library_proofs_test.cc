// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: it reads texts of any length into maps of strings.
#include "bedrock/equivalence/library_proofs.h"

#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::HasSubstr;

// Two that other files can call, `a` and `b`, which call the private `p`, and
// that calls the private `q`.
constexpr std::string_view kA = "function a()\n  symbol a\n";
constexpr std::string_view kB = "function b()\n  symbol b\n";
constexpr std::string_view kP =
    "function p()\n  called by a()\n  called by b()\n  private\n  symbol p\n";
constexpr std::string_view kQ =
    "function q()\n  called by p()\n  private\n  symbol q\n";
constexpr std::string_view kBoth =
    "same\n"
    "proven a\n  goes into p: values all, ends yes\n"
    "  goes into q: values all, ends yes\n"
    "proven b\n  goes into p: values all, ends yes\n"
    "  goes into q: values all, ends yes\n";

struct Given {
  std::string functions = absl::StrCat(kA, kB, kP, kQ);
  std::string report = std::string(kBoth);
  std::string says;
};

// Those of `kBoth`.
constexpr std::string_view kProvenAB = "proven a()\nproven b()\n";

class ProofsTest : public testing::TestWithParam<NamedInput<Given>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(ProofsTest, SaysWhatProvesIt) {
  const Given &given = GetParam().input;
  EXPECT_THAT(LibraryProofs(given.functions, {{given.report}}, {}),
              IsOkAndHolds(given.says));
}

constexpr std::string_view kCarriedP =
    "proven p()\n  by a(): values all, ends yes\n"
    "  by b(): values all, ends yes\n";
constexpr std::string_view kCarriedQ =
    "proven q()\n  by a(): values all, ends yes\n"
    "  by b(): values all, ends yes\n";
constexpr std::string_view kOwedQ =
    "owed q()\n  called by p(), which no guarantee proves\n";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, ProofsTest,
    testing::Values(
        NamedInput<Given>{
            "ThroughAnotherPrivateOne",
            {.says = absl::StrCat(kProvenAB, kCarriedP, kCarriedQ)}},
        NamedInput<Given>{
            "NothingIsToProveOfAGuarantee",
            {.functions = "function bedrock::Guarantee<&a>::Allows(int)\n"
                          "  guarantee lines 3-5\n  symbol allows\n"
                          "function bedrock::Guarantee<&a>::Used()\n"
                          "  symbol used\n",
             .says = "guarantee bedrock::Guarantee<&a>::Allows(int)\n"
                     "owed bedrock::Guarantee<&a>::Used()\n"
                     "  no proven guarantee\n"}},
        NamedInput<Given>{
            "InPartIfOneProofIs",
            {.functions = absl::StrCat(kA, kB, kP),
             .report = "same\nproven a\n  goes into p: values all, ends yes\n"
                       "proven b\n  goes into p: values some, ends yes\n",
             .says = "proven a()\nproven b()\n"
                     "in part p()\n  by a(): values all, ends yes\n"
                     "  by b(): values some, ends yes\n"}},
        NamedInput<Given>{
            "NotIfACallerHasNoGuarantee",
            {.report = "same\nproven a\n  goes into p: values all, ends yes\n",
             .says = absl::StrCat(
                 "proven a()\nowed b()\n  no proven guarantee\n"
                 "owed p()\n  called by b(), which no guarantee proves\n",
                 kOwedQ)}},
        // The proofs that are there are enough, once they assume nothing.
        NamedInput<Given>{
            "AssumesWhatTheProofOfACallerDoes",
            {.functions = absl::StrCat(kA, kB, kP),
             .report = absl::StrCat(kBoth, "  assumes 3\n"),
             .says = "proven a()\nassumes b()\n  its proof assumes 3\n"
                     "assumes p()\n  by a(): values all, ends yes\n"
                     "  by b(): values all, ends yes\n"
                     "  the proof of b() assumes 3\n"}},
        NamedInput<Given>{
            "InPartThoughThatAssumesToo",
            {.functions = absl::StrCat(kA,
                                       "function p()\n  called by a()\n"
                                       "  private\n  symbol p\n"),
             .report = "same\nproven a\n  assumes 3\n"
                       "  goes into p: values some, ends yes\n",
             .says = "assumes a()\n  its proof assumes 3\n"
                     "in part p()\n  by a(): values some, ends yes\n"
                     "  the proof of a() assumes 3\n"}},
        // As when p is called over a stand-in. Of q only the one that goes
        // there is known.
        NamedInput<Given>{
            "NotIfAProofDoesNotGoThere",
            {.report = "same\nproven a\n  goes into p: values all, ends yes\n"
                       "proven b\n  goes into p: values all, ends yes\n"
                       "  goes into q: values all, ends yes\n",
             .says = absl::StrCat(
                 kProvenAB, kCarriedP,
                 "owed q()\n  the proof of a() does not say that it goes into "
                 "it\n")}},
        NamedInput<Given>{
            "NotIfItsAddressIsTaken",
            {.functions = absl::StrCat(kA, kB, kP, "  address taken\n"),
             .says = "proven a()\nproven b()\n"
                     "owed p()\n  address taken\n"}},
        NamedInput<Given>{
            "NotIfMoreMayCallIt",
            {.functions = absl::StrCat(kA, kB, kP,
                                       "  callers unknown: virtual\n"),
             .says = "proven a()\nproven b()\n"
                     "owed p()\n  callers unknown: virtual\n"}},
        NamedInput<Given>{"NotIfNothingCallsIt",
                          {.functions = "function p()\n  private\n  symbol p\n",
                           .says = "owed p()\n  nothing calls it\n"}},
        NamedInput<Given>{
            "NotIfTheyCallEachOther",
            {.functions = absl::StrCat(kA, kB, kP, "  called by q()\n", kQ),
             .says = absl::StrCat(
                 kProvenAB,
                 "owed p()\n  called by q(), which no guarantee proves\n",
                 kOwedQ)}},
        NamedInput<Given>{
            "NotIfItCallsItself",
            {.functions = absl::StrCat(kA, kB, kP, "  called by p()\n"),
             .says = "proven a()\nproven b()\n"
                     "owed p()\n  called by p(), which no guarantee proves\n"}},
        NamedInput<Given>{
            "NotIfItHasNoSymbol",
            {.functions =
                 "function a()\n  symbol a\n"
                 "function t()\n  called by a()\n  private\n  template\n",
             .says = "proven a()\nowed t()\n  no single symbol\n"}},
        // The proof may be of another one than is called.
        NamedInput<Given>{
            "NotIfItHasTwoSymbols",
            {.functions = absl::StrCat(kA, kB, kP, "  symbol p2\n"),
             .says = "proven a()\nproven b()\n"
                     "owed p()\n  no single symbol\n"}},
        // The guarantee is of one of the two `f`, and nobody knows of which.
        NamedInput<Given>{
            "NotIfAnotherHasItsSymbol",
            {.functions = absl::StrCat(kA,
                                       "function f() in a.cc\n  called by a()\n"
                                       "  private\n  symbol f\n"
                                       "function f() in b.cc\n  called by a()\n"
                                       "  private\n  symbol f\n"
                                       "function q()\n  called by f() in b.cc\n"
                                       "  private\n  symbol q\n"),
             .report = "same\nproven a\n  goes into f: values all, ends yes\n"
                       "proven f\n  goes into q: values all, ends yes\n",
             .says = "proven a()\n"
                     "owed f() in a.cc\n  another function has its symbol\n"
                     "owed f() in b.cc\n  another function has its symbol\n"
                     "owed q()\n  called by f() in b.cc, which no guarantee "
                     "proves\n"}},
        NamedInput<Given>{
            "NotIfACallerIsNotKnown",
            {.functions = absl::StrCat(kA, kP),
             .says = "proven a()\n"
                     "owed p()\n  called by b(), which is not in the list\n"}},
        // That is how it is proven, whatever may call it.
        NamedInput<Given>{
            "AGuaranteeOfItsOwnIsEnough",
            {.functions = absl::StrCat(
                 "function p()\n  callers unknown: virtual\n  private\n"
                 "  symbol p\n",
                 kQ),
             .report = "same\nproven p\n  goes into q: values all, ends yes\n",
             .says = "proven p()\n"
                     "proven q()\n  by p(): values all, ends yes\n"}},
        NamedInput<Given>{"ATemplateOfAllIsOwed",
                          {.functions = "function t()\n  template\n",
                           .says = "owed t()\n  no single symbol\n"}}),
    CaseName());

// It may be given one number alone.
TEST(LibraryProofsTest, AClaimIsSaidAndProvesNothing) {
  std::string one =
      "same\nsame c: 1 places\nof: a by c: values all, ends yes\n"
      "of: z by c: values all, ends yes\n";
  std::string two = "same\nof: a by d: values some, ends yes\n";
  EXPECT_THAT(LibraryProofs(kA, {}, {{{"//x:one", one}, {"//x:two", two}}}),
              IsOkAndHolds("owed a()\n  no proven guarantee\n"
                           "  claimed by //x:one, c: values all, ends yes\n"
                           "  claimed by //x:two, d: values some, ends yes\n"));
  EXPECT_THAT(LibraryProofs(kA, {}, {{{"//x:one", "not proven\n"}}}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("not a report of a proof")));
}

// By that its list knows one again that has another name.
TEST(LibraryProofsTest, OneThatIsNotProvenHasTheHashOfWhatItSays) {
  EXPECT_THAT(
      LibraryProofs("function a()\n  body 1\n  symbol a\n"
                    "function b()\n  body 2\n  symbol b\n"
                    "function p()\n  body 3\n  private\n  symbol p\n",
                    {{"same\nproven a\n"}}, {}),
      IsOkAndHolds("proven a()\nowed b()\n  no proven guarantee\n  body 2\n"
                   "owed p()\n  nothing calls it\n  body 3\n"));
}

TEST(LibraryProofsTest, EachReportIsReadOnce) {
  std::string functions = absl::StrCat(kA, kB, kP);
  std::string a = "same\nproven a\n  goes into p: values all, ends yes\n";
  std::string b = "same\nproven b\n  goes into p: values all, ends yes\n";
  EXPECT_THAT(LibraryProofs(functions, {{a, b, a}}, {}),
              IsOkAndHolds(absl::StrCat(kProvenAB, kCarriedP)));
  // Else one could go where the other does not.
  EXPECT_THAT(LibraryProofs(functions, {{a, b, "same\nproven a\n"}}, {}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("two reports say different things of a")));
}

TEST(LibraryProofsTest, WhatItCannotReadIsRefused) {
  EXPECT_THAT(LibraryProofs(kA, {{"not proven\nproven a\n"}}, {}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("not a report of a proof")));
  EXPECT_THAT(LibraryProofs(kA, {{"same\nmay differ: a\n"}}, {}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("not a line of `proven ...`: may differ: a")));
  EXPECT_THAT(LibraryProofs("  private\n", {}, {}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("not a line of `function ...`")));
}

}  // namespace
}  // namespace bedrock
