// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, none tried: it is text that llvm-dis writes, and the pattern is
// re2's, which crux-llvm cannot run.
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "bedrock/proof/planted_proof.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

constexpr int kReached = 12;
constexpr std::string_view kModule =
    "define weak i32 @PlantedInProof_(i32 noundef %0) #1 {\n"
    "  %2 = icmp eq i32 %0, 1234567890\n"
    "  %3 = zext i1 %2 to i32\n"
    "}\n"
    "  %8 = tail call i32 @PlantedInProof_(i32 noundef 12) #9\n"
    "  %9 = call noundef i32 @PlantedInProof_(i32 3)\n"
    "  %7 = add i32 1234567890, 1\n";

TEST(PlantedProofTest, FindsTheMistakesThatTheProofReaches) {
  EXPECT_THAT(MistakesIn(kModule), ElementsAre(3, kReached));
  EXPECT_THAT(MistakesIn("define i32 @f() {\n"), IsEmpty());
}

TEST(PlantedProofTest, TurnsOneOn) {
  std::string on = WithMistakeOn(kModule, kReached);
  EXPECT_THAT(on, HasSubstr("icmp eq i32 %0, 12\n"));
  // Nothing else has the number at the end of a line.
  EXPECT_THAT(on, HasSubstr("add i32 1234567890, 1\n"));
}

TEST(PlantedProofTest, TheMistakeIsThatOfTheRunOrOfTheListAtItsPlace) {
  EXPECT_THAT(MistakeOfRun({}), IsOkAndHolds(0));
  EXPECT_THAT(MistakeOfRun({{"TEST_RUN_NUMBER", "4"}}), IsOkAndHolds(4));
  auto of_list = [](std::string_view run, std::string_view list) {
    return MistakeOfRun({{"TEST_RUN_NUMBER", std::string(run)},
                         {"PLANTED_NUMBERS", std::string(list)}});
  };
  EXPECT_THAT(of_list("1", ",7,9,"), IsOkAndHolds(7));
  EXPECT_THAT(of_list("2", ",7,9,"), IsOkAndHolds(9));
  EXPECT_THAT(of_list("3", ",7,9,"), IsOkAndHolds(0));
  EXPECT_THAT(of_list("1", ",,"), IsOkAndHolds(0));
}

TEST(PlantedProofTest, RefusesWhatIsNoNumber) {
  for (std::string_view run : {"", "0", "x"}) {
    EXPECT_THAT(MistakeOfRun({{"TEST_RUN_NUMBER", std::string(run)}}),
                StatusIs(absl::StatusCode::kInvalidArgument));
  }
  EXPECT_THAT(
      MistakeOfRun({{"TEST_RUN_NUMBER", "1"}, {"PLANTED_NUMBERS", ",x,"}}),
      StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("',x,'")));
}

}  // namespace
}  // namespace bedrock
