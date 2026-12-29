// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof: crux was tried on the smallest part, FindForever, and gave no
// answer (state_graph_test.cc). CheckMachine keeps the states in a hash table
// besides.
#include "bedrock/state_machine/state_machine.h"

#include <cstddef>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::Eq;

// A machine with these steps, by the number of the state.
struct Told {
  using State = size_t;
  using Steps = std::vector<std::pair<size_t, size_t>>;

  std::vector<MachineStep<State>> StepsFrom(State state) const {
    std::vector<MachineStep<State>> result;
    for (auto [from, to] : steps) {
      if (from == state) {
        result.push_back({.name = "To", .number = to, .duty = 0, .next = to});
      }
    }
    return result;
  }

  Steps steps;
};

using Claims = MachineClaims<size_t>;

// chosen: 4, as many as the largest of these has.
constexpr size_t kMost = 4;

absl::StatusOr<size_t> Check(const Told::Steps &steps, const Claims &claims) {
  return CheckMachine(Told{.steps = steps}, 0, claims, kMost);
}

TEST(CheckMachineTest, TellsTheStepsToAStateWhereAClaimDoesNotHold) {
  Claims claims;
  claims.always.push_back(
      {.name = "Not2", .holds = [](size_t state) { return state != 2; }});
  EXPECT_THAT(Check({{0, 1}, {1, 0}, {1, 2}, {0, 3}}, claims),
              StatusIs(absl::StatusCode::kFailedPrecondition,
                       Eq("Not2 does not hold after these steps:\n"
                          "  To 1\n  To 2\n")));
}

TEST(CheckMachineTest, StopsAtTooManyStates) {
  Told::Steps steps;
  for (size_t state = 1; state < kMost; ++state) {
    steps.emplace_back(state - 1, state);
  }
  EXPECT_THAT(Check(steps, {}), IsOkAndHolds(kMost));
  steps.emplace_back(kMost - 1, kMost);
  EXPECT_THAT(Check(steps, {}), StatusIs(absl::StatusCode::kResourceExhausted));
}

// Whatever starts at 0 comes to 2. What is looked for in the graph is
// state_graph_test's claim.
TEST(CheckMachineTest, FindsWhatDoesNotLeadThere) {
  Claims claims;
  claims.leads_to.push_back({.name = "To2",
                             .from = [](size_t state) { return state == 0; },
                             .to = [](size_t state) { return state == 2; }});
  EXPECT_THAT(Check({{0, 1}, {1, 2}, {2, 3}}, claims), IsOk());
  EXPECT_THAT(Check({{0, 1}, {0, 2}}, claims),
              StatusIs(absl::StatusCode::kFailedPrecondition,
                       Eq("To2 does not hold after these steps:\n  To 1\n")));
}

// If 1 is not reached again and again, 2 is where it stays.
TEST(CheckMachineTest, FindsWhatDoesNotSettle) {
  Claims claims;
  claims.settles.push_back({.name = "In2",
                            .given = [](size_t state) { return state != 1; },
                            .holds = [](size_t state) { return state == 2; }});
  EXPECT_THAT(Check({{0, 1}, {1, 0}, {1, 2}}, claims), IsOk());
  EXPECT_THAT(Check({{0, 2}, {2, 0}}, claims),
              StatusIs(absl::StatusCode::kFailedPrecondition,
                       Eq("In2 does not hold after these steps:\n")));
}

TEST(CheckMachineTest, RefusesAClaimAboutNoState) {
  auto never = [](size_t state) { return state == kMost; };
  auto always = [](size_t) { return true; };
  Claims leads_to;
  leads_to.leads_to.push_back({.name = "Led", .from = never, .to = always});
  EXPECT_THAT(Check({{0, 1}}, leads_to),
              StatusIs(absl::StatusCode::kFailedPrecondition,
                       Eq("Led is about no state that is reached")));
  Claims settles;
  settles.settles.push_back({.name = "Kept", .given = never, .holds = always});
  EXPECT_THAT(Check({{0, 1}}, settles),
              StatusIs(absl::StatusCode::kFailedPrecondition,
                       Eq("Kept is about no state that is reached")));
}

}  // namespace
}  // namespace bedrock
