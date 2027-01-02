// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What JudgeEnds says of crux's own output for each proof of
// proof_only/harness_reached_ends.cc.
//
// No proof, none tried: what is asked is what crux-llvm prints. (An end whose
// search times out is in verdict_unit_test alone: crux's clock is off in every
// run, crux.bzl.)
#include <array>
#include <string>
#include <string_view>

#include "bedrock/proof/verdict.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/test_argument.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

struct EndsCase {
  std::string_view name;
  bool is_green = false;
  // The check beside the two ends that crux disproves, if any.
  std::string_view disproved = {};
};

class ReachedEndsTest : public testing::TestWithParam<EndsCase> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(ReachedEndsTest, OnlyAProofThatComesToBothEndsIsGreen) {
  constexpr auto kEnds =
      std::to_array<std::string_view>({"vacuity-accept", "vacuity-refuse"});
  ASSERT_OK_AND_ASSIGN(std::string text,
                       ReadFileToString(TestArgument(GetParam().name)));
  Verdict verdict = JudgeEnds("merged", text, kEnds);
  EXPECT_EQ(verdict.green, GetParam().is_green) << verdict.report;
  if (!GetParam().disproved.empty()) {
    EXPECT_TRUE(Judge("found", text, GetParam().disproved).green) << text;
  }
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, ReachedEndsTest,
    testing::Values(
        EndsCase{.name = "Both", .is_green = true},
        EndsCase{.name = "BothInEachCase", .is_green = true},
        EndsCase{.name = "ContradictionBeforeAccept",
                 .disproved = "vacuity-refuse"},
        EndsCase{.name = "ContradictionBeforeRefuse",
                 .disproved = "vacuity-accept"},
        EndsCase{.name = "FalseGoal", .disproved = "bound"},
        EndsCase{.name = "FalseGoalAfterItsEnd", .disproved = "bound"},
        EndsCase{.name = "FalseGoalAfterTheSame", .disproved = "bound-again"},
        EndsCase{.name = "EndNotReached", .disproved = "vacuity-accept"},
        EndsCase{.name = "MistypedEnd", .disproved = "vacuity-refused"},
        EndsCase{.name = "EndTwice", .disproved = "vacuity-accept"}),
    CaseName());

}  // namespace
}  // namespace bedrock
