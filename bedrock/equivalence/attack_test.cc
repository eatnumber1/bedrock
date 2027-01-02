// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// False claims that the prover once took for true. Each later one that is found
// is added here.
// No proof was tried: the prover asks Z3, another program, and crux-llvm runs
// none.
#include <array>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/property.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

absl::StatusOr<Report> ProveText(std::string_view program,
                                 std::string_view spec_text) {
  ASSIGN_OR_RETURN(Spec spec, ParseSpec(spec_text, program));
  Solver solver(Z3_PATH);
  return Prove(program, std::move(spec), solver, {});
}

std::string Describe(const Report &report) {
  std::string text =
      absl::StrCat("pairs: ", absl::StrJoin(report.pairs(), ", "));
  for (const FunctionReport &function : report.functions) {
    absl::StrAppend(&text, "; ", function.name, ": ",
                    absl::StrJoin(function.failures, ", "));
  }
  return text;
}

// Each is the name of a function in samples/attack.c, and what else of the
// specification it needs.
constexpr auto kFalseClaims = std::to_array<std::string_view>({
    // An address from the bytes of a fill.
    "false_via_memset",
    // An address from a table of itself.
    "false_via_table",
    // A number that is compared with an address, and then written at.
    "false_via_compare",
    // The same, where a function that is called compares.
    "false_via_call",
    // An address that is made anew, bit by bit, each in a branch.
    "false_via_branches\nholds false_via_branches branches_go_on for.cond",
    // Writes by it what another has alone.
    "bad_noalias",
    // A struct, to a part of itself.
    "bad_memmove",
    // Undefined: to a part of itself.
    "bad_overlapping_memcpy",
    // Undefined: from null.
    "gep_null_inbounds",
    // Undefined: from another variable.
    "gep_jump_locals",
    // Gives an address for a copy.
    "bad_fnptr_byval",
    // Gives other upper bits.
    "bad_fnptr_extension",
    // Undefined: nothing set it.
    "bad_uninit_volatile",
});

class AttackTest : public testing::TestWithParam<std::string_view> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(AttackTest, AFalseClaimIsNotProven) {
  ASSERT_OK_AND_ASSIGN(std::string program, ReadFileToString(ATTACK_C_PATH));
  ASSERT_OK_AND_ASSIGN(Report report,
                       ProveText(program, absl::StrCat("true ", GetParam())));
  EXPECT_FALSE(report.same()) << Describe(report);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(All, AttackTest, testing::ValuesIn(kFalseClaims),
                         [](const auto &claim) {
                           return std::string(
                               claim.param.substr(0, claim.param.find('\n')));
                         });

TEST(AttackOnAGlobalTest,
     AnAddressThatIsMadeFromAnotherGlobalIsTakenForGranted) {
  ASSERT_OK_AND_ASSIGN(std::string program, ReadFileToString(ATTACK_C_PATH));
  ASSERT_OK_AND_ASSIGN(Report report,
                       ProveText(program, "true gep_jump_global"));
  EXPECT_THAT(report.pairs(), testing::Contains("memory gep_jump_global"));
}

}  // namespace
}  // namespace bedrock
