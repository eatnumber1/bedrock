// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/state_machine/pool_machine.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/attributes.h"
#include "absl/types/span.h"
#include "bedrock/state_machine/state_machine.h"

namespace bedrock {
namespace {

using At = PoolMachine::At;
using End = PoolMachine::End;
using State = PoolMachine::State;
using Work = PoolMachine::Work;

// The thread that Create starts.
constexpr uint8_t kFirst = 0;

// What is done in the end: each thread's steps, each thread's timeout, each
// submission, and the two of the destructor.
constexpr size_t kTimeOutDuties = PoolMachine::kThreads;
constexpr size_t kSubmitDuties = kTimeOutDuties + PoolMachine::kThreads;
constexpr size_t kSeeNoThreadDuty = kSubmitDuties + PoolMachine::kWorks;
constexpr size_t kJoinLastDuty = kSeeNoThreadDuty + 1;

bool IsSettled(Work work) {
  return work == Work::kDone || work == Work::kWithdrawn;
}

// Whether a thread there has a work, or had one and has not come back for more.
bool IsBusy(At at) {
  return at == At::kLooks || at == At::kStarts || at == At::kRecords ||
         at == At::kRefused || at == At::kCalls;
}

bool IsOver(At at) { return at == At::kNone || at == At::kGone; }

bool IsEnding(At at) { return at == At::kLeaves || at == At::kJoins; }

// Whether `coming` counts a thread there.
bool IsComing(At at) {
  return at == At::kBegins || at == At::kWoken || at == At::kStarts ||
         at == At::kRefused;
}

template <typename List>
void Remove(List &list, uint8_t value) {
  list.erase(absl::c_find(list, value));
}

bool ThreadOnItsWay(const State &state) {
  return state.queue.empty() || state.coming > 0 ||
         absl::c_linear_search(state.at, At::kLooks);
}

bool ComingRight(const State &state) {
  return std::cmp_equal(state.coming, absl::c_count_if(state.at, IsComing));
}

// `count` has those that have not left, and the one that a thread is to start
// until it notes that the system has refused it.
bool CountRight(const State &state) {
  auto has_not_left = [](At at) { return !IsOver(at) && at != At::kJoins; };
  auto counts_another = [](At at) {
    return at == At::kStarts || at == At::kRefused;
  };
  return std::cmp_equal(state.count,
                        absl::c_count_if(state.at, has_not_left) +
                            absl::c_count_if(state.at, counts_another));
}

bool IdleRight(const State &state) {
  return absl::c_count(state.at, At::kSleeps) == std::ssize(state.idle) &&
         absl::c_all_of(state.idle, [&](uint8_t thread) {
           return state.at[thread] == At::kSleeps;
         });
}

bool NamesEnough(const State &state) {
  return !absl::c_linear_search(state.at, At::kStarts) ||
         absl::c_linear_search(state.at, At::kNone);
}

bool FewThreads(const State &state) {
  auto threads = static_cast<size_t>(absl::c_count_if(
      state.at, [](At at) { return !IsOver(at) && !IsEnding(at); }));
  return threads <= state.most + 1;
}

bool AllJoined(const State &state) {
  return state.end != End::kOver ||
         absl::c_count(state.at, At::kNone) == std::ssize(state.at);
}

bool IsKnown(const State &state, uint8_t thread) {
  return thread == PoolMachine::kNoThread || state.handles[thread];
}

bool JoinsKnown(const State &state) {
  for (size_t thread = 0; thread < state.at.size(); ++thread) {
    if (state.at[thread] == At::kJoins &&
        !IsKnown(state, state.other[thread])) {
      return false;
    }
  }
  return IsKnown(state, state.last);
}

bool OneStays(const State &state) {
  return state.end != End::kNo || state.count > 0;
}

// Nor is the pool at its end.
bool NoWorkIsLeft(const State &state) {
  return state.end == End::kNo &&
         !absl::c_linear_search(state.work, Work::kWaiting) &&
         !absl::c_linear_search(state.work, Work::kBegun);
}

bool OneIsLeft(const State &state) {
  return absl::c_count_if(state.at, [](At at) { return !IsOver(at); }) == 1;
}

// Adds a step to `steps`, and gives the state after it, which is `state` until
// the caller changes it.
State &Add(std::vector<MachineStep<State>> &steps ABSL_ATTRIBUTE_LIFETIME_BOUND,
           const State &state, std::string_view name, size_t number,
           std::optional<size_t> duty) {
  steps.push_back(
      {.name = name, .number = number, .duty = duty, .next = state});
  return steps.back().next;
}

// ~BlockingPool has seen that no thread is left.
void AddSeeNoThread(const State &state,
                    std::vector<MachineStep<State>> &steps) {
  if (state.end != End::kWaits || state.count > 0) return;
  Add(steps, state, "SeeNoThread", 0, kSeeNoThreadDuty).end = End::kJoins;
}

// The end of ended_, which joins.
void AddJoinLast(const State &state, std::vector<MachineStep<State>> &steps) {
  if (state.end != End::kJoins || state.at[state.last] != At::kGone) return;
  State &next = Add(steps, state, "JoinLast", 0, kJoinLastDuty);
  next.end = End::kOver;
  next.at[state.last] = At::kNone;
  next.last = PoolMachine::kNoThread;
}

// StartAnother, once the thread is there.
void AddRecord(const State &state, uint8_t thread,
               std::vector<MachineStep<State>> &steps) {
  State &next = Add(steps, state, "Record", thread, thread);
  next.handles[state.other[thread]] = true;
  next.other[thread] = PoolMachine::kNoThread;
  next.at[thread] = At::kCalls;
}

// The end of the Worker that Leave gave back.
void AddJoin(const State &state, uint8_t thread,
             std::vector<MachineStep<State>> &steps) {
  uint8_t other = state.other[thread];
  bool joins = other != PoolMachine::kNoThread;
  if (joins && state.at[other] != At::kGone) return;
  State &next = Add(steps, state, "Join", thread, thread);
  if (joins) {
    next.at[other] = At::kNone;
    next.handles[other] = false;
  }
  next.at[thread] = At::kGone;
  next.other[thread] = PoolMachine::kNoThread;
}

}  // namespace

State PoolMachine::Start() {
  State state;
  state.at[kFirst] = At::kBegins;
  state.coming = 1;
  state.count = 1;
  state.handles[kFirst] = true;
  return state;
}

std::vector<MachineStep<State>> PoolMachine::StepsFrom(
    const State &state) const {
  Steps steps;
  for (uint8_t work = 0; work < kWorks; ++work) AddSubmits(state, work, steps);
  AddDestroy(state, steps);
  AddSeeNoThread(state, steps);
  AddJoinLast(state, steps);
  for (uint8_t thread = 0; thread < kThreads; ++thread) {
    AddThreadSteps(state, thread, steps);
  }
  return steps;
}

// Submit, with WakeOne, and Withdraw.
void PoolMachine::AddSubmits(const State &state, uint8_t work,
                             Steps &steps) const {
  if (state.end != End::kNo) return;
  if (state.work[work] == Work::kWaiting && options_.may_withdraw) {
    State &next = Add(steps, state, "Withdraw", work, std::nullopt);
    next.work[work] = Work::kWithdrawn;
    Remove(next.queue, work);
  }
  if (state.work[work] != Work::kNew) return;
  State submitted = state;
  submitted.work[work] = Work::kWaiting;
  submitted.queue.push_back(work);
  if (state.idle.empty() || options_.mistake == Mistake::kWakeNobody) {
    Add(steps, submitted, "Submit", work, kSubmitDuties + work);
    return;
  }
  // Any thread that sleeps: which one TakeBestFor takes, by the CPU of the
  // caller and by who slept last, is a matter of speed.
  for (uint8_t sleeper : state.idle) {
    State &next = Add(steps, submitted, "Submit", work, kSubmitDuties + work);
    Remove(next.idle, sleeper);
    next.at[sleeper] = At::kWoken;
    ++next.coming;
  }
}

// ~BlockingPool. No call waits for what is never submitted.
void PoolMachine::AddDestroy(const State &state, Steps &steps) const {
  bool last_is_missing =
      options_.wait_for_last && state.work.back() == Work::kNew &&
      absl::c_count(state.work, Work::kNew) < std::ssize(state.work);
  if (!options_.may_end || state.end != End::kNo || last_is_missing) return;
  State &next = Add(steps, state, "Destroy", 0, std::nullopt);
  next.end = End::kWaits;
  for (uint8_t sleeper : state.idle) next.at[sleeper] = At::kWoken;
  next.coming += state.idle.size();
  next.idle.clear();
}

// Take, once `thread` has the lock and coming_ does not count it.
void PoolMachine::Look(State &state, uint8_t thread) const {
  if (!state.queue.empty() &&
      (options_.mistake != Mistake::kEndWithWork || state.end == End::kNo)) {
    Begin(state, thread);
  } else if (state.end != End::kNo) {
    state.at[thread] = At::kLeaves;
  } else {
    state.at[thread] = At::kSleeps;
    state.idle.push_back(thread);
  }
}

// `thread` takes the first work, and is to start another thread if none is on
// its way to the next.
void PoolMachine::Begin(State &state, uint8_t thread) const {
  size_t busy = static_cast<size_t>(absl::c_count_if(state.at, IsBusy)) +
                (IsBusy(state.at[thread]) ? 0 : 1);
  state.most = std::max(state.most, busy);
  uint8_t work = state.queue.front();
  state.queue.erase(state.queue.begin());
  state.work[work] = Work::kBegun;
  state.has[thread] = work;
  bool one_comes =
      state.coming > 0 && options_.mistake != Mistake::kCountNoWokenThread;
  if (one_comes || !state.idle.empty() ||
      options_.mistake == Mistake::kStartNone ||
      options_.mistake == Mistake::kStartAfterTheCall) {
    state.at[thread] = At::kCalls;
    return;
  }
  state.at[thread] = At::kStarts;
  ++state.coming;
  ++state.count;
}

// Run's beginning and Take.
void PoolMachine::AddArrives(const State &state, uint8_t thread,
                             Steps &steps) const {
  State arrived = state;
  --arrived.coming;
  Look(Add(steps, arrived, "Arrive", thread, thread), thread);
  // Without an umask of its own, as unshare(2) gives it with ENOMEM.
  if (options_.may_refuse && thread != kFirst) {
    Add(steps, arrived, "ArriveRefused", thread, std::nullopt).at[thread] =
        At::kLeaves;
  }
}

// Thread::Start.
void PoolMachine::AddStarts(const State &state, uint8_t thread,
                            Steps &steps) const {
  // Any name would do.
  const auto *free = absl::c_find(state.at, At::kNone);
  if (free != state.at.end()) {
    State &next = Add(steps, state, "Start", thread, thread);
    auto started = static_cast<uint8_t>(free - state.at.begin());
    next.at[thread] = At::kRecords;
    next.at[started] = At::kBegins;
    next.other[thread] = started;
  }
  if (options_.may_refuse) {
    Add(steps, state, "StartRefused", thread, thread).at[thread] = At::kRefused;
  }
}

// StartAnother, once the system has refused it.
void PoolMachine::AddRecordRefusal(const State &state, uint8_t thread,
                                   Steps &steps) const {
  State &next = Add(steps, state, "RecordRefusal", thread, thread);
  if (options_.mistake != Mistake::kForgetARefusal) --next.coming;
  --next.count;
  next.at[thread] = At::kCalls;
}

// The call returns.
void PoolMachine::AddReturn(const State &state, uint8_t thread,
                            Steps &steps) const {
  uint8_t work = state.has[thread];
  if (options_.wait_for_last && work != kWorks - 1 &&
      !IsSettled(state.work.back())) {
    return;
  }
  State &next = Add(steps, state, "Return", thread, thread);
  next.work[work] = Work::kDone;
  next.has[thread] = 0;
  next.at[thread] = At::kLooks;
}

// Leave, which first waits for the thread's own handle.
void PoolMachine::AddLeave(const State &state, uint8_t thread,
                           Steps &steps) const {
  if (!state.handles[thread] &&
      options_.mistake != Mistake::kEndWithoutAHandle) {
    return;
  }
  State &next = Add(steps, state, "Leave", thread, thread);
  --next.count;
  next.last = thread;
  next.other[thread] = state.last;
  next.at[thread] = At::kJoins;
}

// WaitUntilWoken returns because of kIdleTime. The only thread that sleeps goes
// on. In the code the first to sleep has no timeout either, until it is woken.
void PoolMachine::AddTimeOut(const State &state, uint8_t thread,
                             Steps &steps) const {
  if (state.idle.size() == 1 && options_.mistake != Mistake::kAllMayTimeOut) {
    return;
  }
  bool in_the_end =
      options_.time_passes && options_.mistake != Mistake::kNoTimePasses;
  State &next = Add(steps, state, "TimeOut", thread,
                    in_the_end ? std::optional<size_t>(kTimeOutDuties + thread)
                               : std::nullopt);
  Remove(next.idle, thread);
  next.at[thread] = At::kLeaves;
}

void PoolMachine::AddThreadSteps(const State &state, uint8_t thread,
                                 Steps &steps) const {
  switch (state.at[thread]) {
    case At::kNone:
    case At::kGone:
      break;
    case At::kBegins:
      AddArrives(state, thread, steps);
      break;
    case At::kSleeps:
      AddTimeOut(state, thread, steps);
      break;
    case At::kWoken: {
      // WaitUntilWoken returns because of WakeOne.
      State &next = Add(steps, state, "Awake", thread, thread);
      --next.coming;
      Look(next, thread);
      break;
    }
    case At::kLooks:
      Look(Add(steps, state, "LookAgain", thread, thread), thread);
      break;
    case At::kStarts:
      AddStarts(state, thread, steps);
      break;
    case At::kRecords:
      AddRecord(state, thread, steps);
      break;
    case At::kRefused:
      AddRecordRefusal(state, thread, steps);
      break;
    case At::kCalls:
      AddReturn(state, thread, steps);
      break;
    case At::kLeaves:
      AddLeave(state, thread, steps);
      break;
    case At::kJoins:
      AddJoin(state, thread, steps);
      break;
  }
}

MachineClaims<State> PoolMachine::Claims() const {
  MachineClaims<State> claims;
  auto always = [&](std::string_view name,
                    MachineClaims<State>::Predicate holds) {
    claims.always.push_back({.name = name, .holds = std::move(holds)});
  };
  always("IdleRight", IdleRight);
  always("NamesEnough", NamesEnough);
  always("ComingRight", ComingRight);
  always("CountRight", CountRight);
  always("FewThreads", FewThreads);
  always("AllJoined", AllJoined);
  always("JoinsKnown", JoinsKnown);
  always("OneStays", OneStays);
  if (!options_.may_refuse) always("ThreadOnItsWay", ThreadOnItsWay);
  if (options_.may_end) {
    claims.leads_to.push_back(
        {.name = "EndEnds",
         .from = [](const State &state) { return state.end == End::kWaits; },
         .to = [](const State &state) { return state.end == End::kOver; }});
  }
  for (size_t work = 0; work < kWorks; ++work) {
    claims.leads_to.push_back({.name = "EveryWorkRuns",
                               .from =
                                   [work](const State &state) {
                                     return state.work.at(work) ==
                                            Work::kWaiting;
                                   },
                               .to =
                                   [work](const State &state) {
                                     return IsSettled(state.work.at(work));
                                   }});
  }
  if (options_.time_passes) {
    claims.settles.push_back(
        {.name = "Shrinks", .given = NoWorkIsLeft, .holds = OneIsLeft});
  }
  return claims;
}

absl::Span<const PoolRun> PoolRuns() {
  // The numbers are those that TLC found for the TLA+ model of the pool that
  // was written by hand, before this one took its place. They say so only of
  // the machine as it was then: TLC judges the graph that this machine makes,
  // not its steps, so a number that changes has nothing independent behind it.
  static constexpr auto kRuns = std::to_array<PoolRun>({
      // Calls that wait for one another, as those for a lock wait for the
      // unlock.
      {.name = "pool_dependent",
       .options = {.wait_for_last = true,
                   .may_withdraw = true,
                   .may_end = true},
       .states = 20517},
      // A system that may refuse each thread after the first, or its umask.
      {.name = "pool_refused",
       .options = {.may_refuse = true, .may_withdraw = true, .may_end = true},
       .states = 39211},
      // Time that passes.
      {.name = "pool_shrinks",
       .options = {.time_passes = true},
       .states = 9755},
      // That TLC can find a claim about the end that does not hold.
      {.name = "pool_no_time",
       .options = {.time_passes = true,
                   .mistake = PoolMachine::Mistake::kNoTimePasses},
       .states = 9755},
  });
  return kRuns;
}

}  // namespace bedrock
