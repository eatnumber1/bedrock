// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The rule of release_acquire.h against the verdicts that others published on
// the classic litmus tests, for every order of the threads' steps.

// [Batty] is M. Batty and others, Mathematizing C++ Concurrency, POPL 2011,
// section 3, cl.cam.ac.uk/~pes20/cpp/popl085ap-sewell.pdf. [Linux] is the
// kernel's litmus tests, github.com/torvalds/linux, memory-model, for its full
// barrier smp_mb(). That a barrier is a read-modify-write of one word is also
// what O. Lahav and others say, Taming release-acquire consistency, POPL 2016,
// the slides, cs.tau.ac.il/~orilahav/papers/popl16.pdf: "Model SC-fences as
// acquire/release atomic updates of a distinguished fence location."

#include "bedrock/sqlite_proof/proof_only/release_acquire.h"

#include <array>
#include <cstddef>
#include <cstdint>

#include "bedrock/proof/proved_test.h"

namespace bedrock {
namespace {

constexpr size_t kThreads = 4;
constexpr size_t kLongest = 3;
constexpr Step kNever = {.round = 0, .place = UINT32_MAX};

enum class Kind : uint8_t { kNone, kStore, kLoad, kBarrier };
struct Operation {
  Kind kind = Kind::kNone;
  char place = 0;
  uint32_t value = 0;
};
constexpr uint32_t kOld = 0;  // what each place has before the threads start
constexpr uint32_t kNew = 1;
constexpr uint32_t kNewer = 2;
constexpr Operation Write(char place, uint32_t value) {
  return {.kind = Kind::kStore, .place = place, .value = value};
}
constexpr Operation Read(char place) {
  return {.kind = Kind::kLoad, .place = place};
}
constexpr Operation kFence = {.kind = Kind::kBarrier};
using Program = std::array<std::array<Operation, kLongest>, kThreads>;

// How many steps of each thread a thread has seen. A thread's operation at
// `index` is its step `index` + 1.
using View = std::array<uint32_t, kThreads>;
View Seen(const View &seen, const View &what, bool if_this) {
  View all = {};
  for (size_t i = 0; i < kThreads; ++i) {
    Step step = {.round = 0, .place = seen[i]};
    See(step, {.round = 0, .place = if_this ? what[i] : 0});
    all[i] = step.place;
  }
  return all;
}

// One run of a program, in any order of its steps. Every step goes through all
// operations and changes something for the chosen one alone: with values that
// depend on the choice, and no branches, the prover has one path.
struct Run {
  bool possible = true;
  // What each load saw.
  std::array<std::array<uint32_t, kLongest>, kThreads> saw = {};

  View done = {};
  std::array<View, kThreads> view = {};
  // What the thread had seen at each of its stores.
  std::array<std::array<View, kLongest>, kThreads> at_store = {};
  View fence = {};
};

// The store that a load sees, and the next one to that place.
struct Sight {
  uint32_t value = kOld;
  Step store = {};
  Step next = kNever;
  View seen_by_store = {};
  bool passed = false;
};

// Goes on to the next store of the place, the one at `index` of its thread.
void GoOn(Sight &sight, const Operation &operation, uint32_t index,
          const View &at_store) {
  bool later = Any32UpTo("sees this store or a later one", 1) == 1;
  bool is_next = !sight.passed && !later;
  bool passed = sight.passed || !later;
  sight.passed = passed;
  sight.next = {.round = 0, .place = is_next ? index + 1 : sight.next.place};
  sight.store = {.round = 0, .place = passed ? sight.store.place : index + 1};
  sight.value = passed ? sight.value : operation.value;
  for (size_t i = 0; i < kThreads; ++i) {
    sight.seen_by_store[i] = passed ? sight.seen_by_store[i] : at_store[i];
  }
}

void Load(Run &run, const Program &program, size_t thread, size_t index,
          bool chosen) {
  char place = program[thread][index].place;
  Sight sight;
  size_t writer = thread;
  for (size_t other = 0; other < kThreads; ++other) {
    for (uint32_t i = 0; i < kLongest; ++i) {
      const Operation &operation = program[other][i];
      if (operation.kind != Kind::kStore || operation.place != place) continue;
      writer = other;
      GoOn(sight, operation, i, run.at_store[other][i]);
    }
  }
  Step seen = {.round = 0, .place = run.view[thread][writer]};
  Step end = {.round = 0, .place = run.done[writer] + 1};
  bool may_see = MaySee(sight.store, sight.next, seen, end);
  run.possible = run.possible && (!chosen || may_see);
  run.view[thread] = Seen(run.view[thread], sight.seen_by_store, chosen);
  run.saw[thread][index] = chosen ? sight.value : run.saw[thread][index];
}

void Do(Run &run, const Program &program, size_t thread, size_t index,
        bool chosen) {
  View &view = run.view[thread];
  view[thread] = chosen ? static_cast<uint32_t>(index) + 1 : view[thread];
  switch (program[thread][index].kind) {
    case Kind::kNone:
      break;
    case Kind::kStore:
      run.at_store[thread][index] =
          Seen(run.at_store[thread][index], view, chosen);
      break;
    case Kind::kLoad:
      Load(run, program, thread, index, chosen);
      break;
    case Kind::kBarrier:
      view = Seen(view, run.fence, chosen);
      run.fence = Seen(run.fence, view, chosen);
      break;
  }
}

size_t CountSteps(const Program &program) {
  size_t steps = 0;
  for (const auto &thread : program) {
    for (const Operation &operation : thread) {
      if (operation.kind != Kind::kNone) ++steps;
    }
  }
  return steps;
}

// The next step of any thread.
void AnyStep(Run &run, const Program &program) {
  uint32_t next = Any32UpTo("thread", kThreads - 1);
  bool ran = false;
  for (size_t thread = 0; thread < kThreads; ++thread) {
    uint32_t done = run.done[thread];
    for (size_t i = 0; i < kLongest; ++i) {
      if (program[thread][i].kind == Kind::kNone) continue;
      bool chosen = next == thread && done == i;
      Do(run, program, thread, i, chosen);
      ran = ran || chosen;
    }
    run.done[thread] = done + (next == thread ? 1 : 0);
  }
  run.possible = run.possible && ran;
}

Run AnyRun(const Program &program) {
  Run run;
  size_t steps = CountSteps(program);
  for (size_t step = 0; step < steps; ++step) AnyStep(run, program);
  return run;
}

// [Batty]: "In C++0x this behaviour is allowed if those four actions are
// relaxed, for release/consume pairs and for release/acquire pairs." [Linux]:
// SB with a barrier in each thread, "Result: Never".
PROOF(ReleaseAcquireTest, StoreBuffering) {
  Run plain =
      AnyRun({{{Write('x', kNew), Read('y')}, {Write('y', kNew), Read('x')}}});
  bool both_old =
      plain.possible && plain.saw[0][1] == kOld && plain.saw[1][1] == kOld;
  SOMETIMES(both_old);
  Run fenced = AnyRun({{{Write('x', kNew), kFence, Read('y')},
                        {Write('y', kNew), kFence, Read('x')}}});
  bool both_old_fenced =
      fenced.possible && fenced.saw[0][2] == kOld && fenced.saw[1][2] == kOld;
  EXPECT_FALSE(both_old_fenced);
}

// [Batty]: "with a release/acquire pair it is" guaranteed to see the data.
PROOF(ReleaseAcquireTest, MessagePassing) {
  Run run =
      AnyRun({{{Write('x', kNew), Write('y', kNew)}, {Read('y'), Read('x')}}});
  bool flag = run.possible && run.saw[1][0] == kNew;
  SOMETIMES(flag);
  bool old_data = flag && run.saw[1][1] == kOld;
  EXPECT_FALSE(old_data);
}

// [Batty]: "It is not allowed for release/acquire".
PROOF(ReleaseAcquireTest, LoadBuffering) {
  Run run =
      AnyRun({{{Read('x'), Write('y', kNew)}, {Read('y'), Write('x', kNew)}}});
  bool one_new = run.possible && run.saw[0][0] == kNew;
  SOMETIMES(one_new);
  bool both_new = one_new && run.saw[1][0] == kNew;
  EXPECT_FALSE(both_new);
}

// [Batty], of the first thread's write: "With relaxed atomics, this is not
// guaranteed, [...] while with release/acquires it is".
PROOF(ReleaseAcquireTest, WriteToReadCausality) {
  Run run = AnyRun({{{Write('x', kNew)},
                     {Read('x'), Write('y', kNew)},
                     {Read('y'), Read('x')}}});
  bool chain = run.possible && run.saw[1][0] == kNew && run.saw[2][0] == kNew;
  SOMETIMES(chain);
  bool old_data = chain && run.saw[2][1] == kOld;
  EXPECT_FALSE(old_data);
}

// [Batty], whether two threads see two writes in different orders: "With
// relaxed, release/acquire, or release/consume atomics, they can." [Linux]:
// IRIW with a barrier in each reader, "Result: Never".
PROOF(ReleaseAcquireTest, IndependentReadsOfIndependentWrites) {
  Run plain = AnyRun({{{Read('x'), Read('y')},
                       {Read('y'), Read('x')},
                       {Write('x', kNew)},
                       {Write('y', kNew)}}});
  bool two_orders = plain.possible && plain.saw[0][0] == kNew &&
                    plain.saw[0][1] == kOld && plain.saw[1][0] == kNew &&
                    plain.saw[1][1] == kOld;
  SOMETIMES(two_orders);
  Run fenced = AnyRun({{{Read('x'), kFence, Read('y')},
                        {Read('y'), kFence, Read('x')},
                        {Write('x', kNew)},
                        {Write('y', kNew)}}});
  bool two_orders_fenced = fenced.possible && fenced.saw[0][0] == kNew &&
                           fenced.saw[0][2] == kOld &&
                           fenced.saw[1][0] == kNew && fenced.saw[1][2] == kOld;
  EXPECT_FALSE(two_orders_fenced);
}

// The standard's own verdicts, N4861 [intro.races]/15 to /18: coherence of two
// reads, of a read and a later write, and of a write and a later read.
PROOF(ReleaseAcquireTest, Coherence) {
  Run run = AnyRun({{{Write('x', kNew), Write('x', kNewer), Read('x')},
                     {Read('x'), Read('x')},
                     {Read('y'), Write('y', kNew)}}});
  bool both = run.possible && run.saw[1][0] == kNew && run.saw[1][1] == kNewer;
  SOMETIMES(both);
  bool backwards = run.possible && run.saw[1][0] > run.saw[1][1];
  EXPECT_FALSE(backwards);
  bool from_later = run.possible && run.saw[2][0] == kNew;
  EXPECT_FALSE(from_later);
  bool from_before = run.possible && run.saw[0][2] != kNewer;
  EXPECT_FALSE(from_before);
}

}  // namespace
}  // namespace bedrock
