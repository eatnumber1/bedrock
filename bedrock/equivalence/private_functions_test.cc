// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: it reads texts of any length into maps of strings.
#include "bedrock/equivalence/private_functions.h"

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

class CarriedTest : public testing::TestWithParam<NamedInput<Given>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(CarriedTest, SaysWhatProvesIt) {
  const Given &given = GetParam().input;
  EXPECT_THAT(CarriedBy(given.functions, {{given.report}}),
              IsOkAndHolds(given.says));
}

constexpr std::string_view kCarriedP =
    "carried p()\n  by a(): values all, ends yes\n"
    "  by b(): values all, ends yes\n";
constexpr std::string_view kCarriedQ =
    "carried q()\n  by a(): values all, ends yes\n"
    "  by b(): values all, ends yes\n";
constexpr std::string_view kOwedQ =
    "owed q()\n  called by p(), which no guarantee proves\n";

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, CarriedTest,
    testing::Values(
        NamedInput<Given>{"ThroughAnotherPrivateOne",
                          {.says = absl::StrCat(kCarriedP, kCarriedQ)}},
        NamedInput<Given>{
            "InPartIfOneProofIs",
            {.functions = absl::StrCat(kA, kB, kP),
             .report = "same\nproven a\n  goes into p: values all, ends yes\n"
                       "proven b\n  goes into p: values some, ends yes\n",
             .says = "in part p()\n  by a(): values all, ends yes\n"
                     "  by b(): values some, ends yes\n"}},
        NamedInput<Given>{
            "NotIfACallerHasNoGuarantee",
            {.report = "same\nproven a\n  goes into p: values all, ends yes\n",
             .says = absl::StrCat(
                 "owed p()\n  called by b(), which no guarantee proves\n",
                 kOwedQ)}},
        NamedInput<Given>{
            "NotIfTheProofOfACallerAssumes",
            {.report = absl::StrCat(kBoth, "  assumes 3\n"),
             .says = absl::StrCat(
                 "owed p()\n  called by b(), whose proof assumes 3\n",
                 kOwedQ)}},
        // As when p is called over a stand-in. Of q only the one that goes
        // there is known.
        NamedInput<Given>{
            "NotIfAProofDoesNotGoThere",
            {.report = "same\nproven a\n  goes into p: values all, ends yes\n"
                       "proven b\n  goes into p: values all, ends yes\n"
                       "  goes into q: values all, ends yes\n",
             .says = absl::StrCat(
                 kCarriedP,
                 "owed q()\n  the proof of a() does not say that it goes into "
                 "it\n")}},
        NamedInput<Given>{
            "NotIfItsAddressIsTaken",
            {.functions = absl::StrCat(kA, kB, kP, "  address taken\n"),
             .says = "owed p()\n  address taken\n"}},
        NamedInput<Given>{
            "NotIfMoreMayCallIt",
            {.functions = absl::StrCat(kA, kB, kP,
                                       "  callers unknown: virtual\n"),
             .says = "owed p()\n  callers unknown: virtual\n"}},
        NamedInput<Given>{"NotIfNothingCallsIt",
                          {.functions = "function p()\n  private\n  symbol p\n",
                           .says = "owed p()\n  nothing calls it\n"}},
        NamedInput<Given>{
            "NotIfTheyCallEachOther",
            {.functions = absl::StrCat(kA, kB, kP, "  called by q()\n", kQ),
             .says = absl::StrCat(
                 "owed p()\n  called by q(), which no guarantee proves\n",
                 kOwedQ)}},
        NamedInput<Given>{
            "NotIfItCallsItself",
            {.functions = absl::StrCat(kA, kB, kP, "  called by p()\n"),
             .says = "owed p()\n  called by p(), which no guarantee proves\n"}},
        NamedInput<Given>{
            "NotIfItHasNoSymbol",
            {.functions =
                 "function a()\n  symbol a\n"
                 "function t()\n  called by a()\n  private\n  template\n",
             .says = "owed t()\n  no single symbol\n"}},
        // The proof may be of another one than is called.
        NamedInput<Given>{
            "NotIfItHasTwoSymbols",
            {.functions = absl::StrCat(kA, kB, kP, "  symbol p2\n"),
             .says = "owed p()\n  no single symbol\n"}},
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
             .says = "owed f() in a.cc\n  another function has its symbol\n"
                     "owed f() in b.cc\n  another function has its symbol\n"
                     "owed q()\n  called by f() in b.cc, which no guarantee "
                     "proves\n"}},
        NamedInput<Given>{
            "NotIfACallerIsNotKnown",
            {.functions = absl::StrCat(kA, kP),
             .says = "owed p()\n  called by b(), which is not in the list\n"}},
        // That is how it is proven, whatever its callers are.
        NamedInput<Given>{
            "AGuaranteeOfItsOwnIsEnough",
            {.report = "same\nproven p\n  goes into q: values all, ends yes\n",
             .says = "carried q()\n  by p(): values all, ends yes\n"}}),
    CaseName());

TEST(CarriedByTest, EachReportIsReadOnce) {
  std::string functions = absl::StrCat(kA, kB, kP);
  std::string a = "same\nproven a\n  goes into p: values all, ends yes\n";
  std::string b = "same\nproven b\n  goes into p: values all, ends yes\n";
  EXPECT_THAT(CarriedBy(functions, {{a, b, a}}), IsOkAndHolds(kCarriedP));
  // Else one could go where the other does not.
  EXPECT_THAT(CarriedBy(functions, {{a, b, "same\nproven a\n"}}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("two reports say different things of a")));
}

TEST(CarriedByTest, WhatItCannotReadIsRefused) {
  EXPECT_THAT(CarriedBy(kA, {{"not proven\nproven a\n"}}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("no report of proven guarantees")));
  EXPECT_THAT(CarriedBy(kA, {{"same\nmay differ: a\n"}}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("not a line of `proven ...`: may differ: a")));
  EXPECT_THAT(CarriedBy("  private\n", {}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("not a line of `function ...`")));
}

}  // namespace
}  // namespace bedrock
