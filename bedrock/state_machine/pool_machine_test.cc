// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof: this goes through every state of a finite machine, which is one.
// crux was tried on the search itself and gave no answer
// (bedrock/state_machine/state_graph_test.cc).
#include "bedrock/state_machine/pool_machine.h"

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/state_machine/state_machine.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::SizeIs;
using ::testing::StartsWith;

// More than any of these runs has.
constexpr size_t kMostStates = 100'000;

constexpr PoolMachine::Options kDependent = {
    .wait_for_last = true, .may_withdraw = true, .may_end = true};
constexpr PoolMachine::Options kRefused = {
    .may_refuse = true, .may_withdraw = true, .may_end = true};
constexpr PoolMachine::Options kShrinks = {.time_passes = true};

struct Run {
  std::string_view name;
  PoolMachine::Options options;
  // As many as TLC finds for formal/blocking_pool.tla.
  size_t states;
};

class PoolMachineRuns : public ::testing::TestWithParam<Run> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PoolMachineRuns, HoldsInAsManyStatesAsTheModelHas) {
  PoolMachine machine(GetParam().options);
  EXPECT_THAT(CheckMachine(machine, PoolMachine::Start(), machine.Claims(),
                           kMostStates),
              IsOkAndHolds(GetParam().states));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(All, PoolMachineRuns,
                         ::testing::Values(Run{"Dependent", kDependent, 20517},
                                           Run{"Refused", kRefused, 39211},
                                           Run{"Shrinks", kShrinks, 9755}),
                         CaseName());

struct Broken {
  std::string_view name;
  std::string_view claim;
  PoolMachine::Mistake mistake;
  PoolMachine::Options options;
};

class PoolMachineMistakes : public ::testing::TestWithParam<Broken> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PoolMachineMistakes, BreaksItsClaim) {
  PoolMachine::Options options = GetParam().options;
  options.mistake = GetParam().mistake;
  PoolMachine machine(options);
  EXPECT_THAT(
      CheckMachine(machine, PoolMachine::Start(), machine.Claims(),
                   kMostStates),
      StatusIs(absl::StatusCode::kFailedPrecondition,
               StartsWith(absl::StrCat(GetParam().claim, " does not hold"))));
}

using Mistake = PoolMachine::Mistake;
// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, PoolMachineMistakes,
    ::testing::Values(Broken{"AllMayTimeOut", "ThreadOnItsWay",
                             Mistake::kAllMayTimeOut, kDependent},
                      Broken{"CountNoWokenThread", "FewThreads",
                             Mistake::kCountNoWokenThread, kDependent},
                      Broken{"EndWithWork", "ThreadOnItsWay",
                             Mistake::kEndWithWork, kDependent},
                      Broken{"EndWithoutAHandle", "JoinsKnown",
                             Mistake::kEndWithoutAHandle, kDependent},
                      Broken{"ForgetARefusal", "ComingRight",
                             Mistake::kForgetARefusal, kRefused},
                      Broken{"StartAfterTheCall", "ThreadOnItsWay",
                             Mistake::kStartAfterTheCall, kDependent},
                      Broken{"StartNone", "ThreadOnItsWay", Mistake::kStartNone,
                             kDependent},
                      Broken{"WakeNobody", "ThreadOnItsWay",
                             Mistake::kWakeNobody, kDependent}),
    CaseName());

using At = PoolMachine::At;
using State = PoolMachine::State;

// The pool, but nothing says that the steps called `step` come in the end.
struct WithoutDuty {
  using State = PoolMachine::State;

  std::vector<MachineStep<State>> StepsFrom(const State &state) const {
    std::vector<MachineStep<State>> steps = pool.StepsFrom(state);
    for (MachineStep<State> &one : steps) {
      if (one.name == step) one.duty = std::nullopt;
    }
    return steps;
  }

  PoolMachine pool;
  std::string_view step;
};

struct WhatIsNotDone {
  std::string_view name;
  std::string_view claim;
  std::string_view step;
  PoolMachine::Options options;
};

class PoolMachineClaimsAboutTheEnd
    : public ::testing::TestWithParam<WhatIsNotDone> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PoolMachineClaimsAboutTheEnd, FailWithoutTheirStep) {
  PoolMachine pool(GetParam().options);
  MachineClaims<State> claims = pool.Claims();
  claims.always.clear();
  EXPECT_THAT(
      CheckMachine(WithoutDuty{.pool = pool, .step = GetParam().step},
                   PoolMachine::Start(), claims, kMostStates),
      StatusIs(absl::StatusCode::kFailedPrecondition,
               StartsWith(absl::StrCat(GetParam().claim, " does not hold"))));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, PoolMachineClaimsAboutTheEnd,
    ::testing::Values(
        WhatIsNotDone{"AWork", "EveryWorkRuns", "Awake", kShrinks},
        WhatIsNotDone{"TheLastJoin", "EndEnds", "JoinLast", kDependent},
        WhatIsNotDone{"TheTimeOuts", "Shrinks", "TimeOut", kShrinks}),
    CaseName());

// Which claims about each state do not hold in `state`.
std::vector<std::string_view> BrokenIn(const State &state) {
  MachineClaims<State> claims = PoolMachine(kShrinks).Claims();
  std::vector<std::string_view> broken;
  for (const auto &claim : claims.always) {
    if (!claim.holds(state)) broken.push_back(claim.name);
  }
  return broken;
}

// The start, but its one thread is at `at` and on its way to no work.
State With(At at) {
  State state = PoolMachine::Start();
  state.at[0] = at;
  state.coming = 0;
  state.count = at == At::kGone || at == At::kJoins ? 0 : 1;
  return state;
}

// No mistake of the machine leads to these.
TEST(PoolMachineClaimsTest, EachFailsInAStateThatItIsAbout) {
  EXPECT_THAT(BrokenIn(PoolMachine::Start()), IsEmpty());

  EXPECT_THAT(BrokenIn(With(At::kSleeps)), ElementsAre("IdleRight"));
  State another_sleeps = With(At::kSleeps);
  another_sleeps.idle.push_back(1);
  EXPECT_THAT(BrokenIn(another_sleeps), ElementsAre("IdleRight"));

  State all_over = With(At::kGone);
  all_over.end = PoolMachine::End::kOver;
  EXPECT_THAT(BrokenIn(all_over), ElementsAre("AllJoined"));

  State joins_unknown = With(At::kJoins);
  joins_unknown.other[0] = 1;
  joins_unknown.end = PoolMachine::End::kWaits;
  EXPECT_THAT(BrokenIn(joins_unknown), ElementsAre("JoinsKnown"));

  EXPECT_THAT(BrokenIn(With(At::kGone)), ElementsAre("OneStays"));
}

TEST(PoolMachineClaimsTest, CountIsOfThoseThatHaveNotLeft) {
  State state = With(At::kCalls);
  state.count = 2;
  EXPECT_THAT(BrokenIn(state), ElementsAre("CountRight"));
}

TEST(PoolMachineClaimsTest, AThreadThatLooksIsOnItsWay) {
  State state = With(At::kLooks);
  state.queue.push_back(0);
  EXPECT_THAT(BrokenIn(state), IsEmpty());
  state.at[0] = At::kCalls;
  EXPECT_THAT(BrokenIn(state), ElementsAre("ThreadOnItsWay"));
}

TEST(PoolMachineClaimsTest, ShrinksIsAboutAPoolThatHasNotEnded) {
  MachineClaims<State> claims = PoolMachine(kShrinks).Claims();
  ASSERT_THAT(claims.settles, SizeIs(1));
  State state = PoolMachine::Start();
  EXPECT_TRUE(claims.settles[0].given(state));
  state.end = PoolMachine::End::kWaits;
  EXPECT_FALSE(claims.settles[0].given(state));
}

TEST(PoolMachineTest, StartsNoThreadWithoutAName) {
  State state = With(At::kStarts);
  state.at.fill(At::kGone);
  state.at[0] = At::kStarts;
  state.coming = 1;
  state.count = 2;
  EXPECT_THAT(BrokenIn(state), ElementsAre("NamesEnough"));
  EXPECT_THAT(PoolMachine(kShrinks).StepsFrom(state),
              Not(Contains(Field(&MachineStep<State>::name, "Start"))));
}

}  // namespace
}  // namespace bedrock
