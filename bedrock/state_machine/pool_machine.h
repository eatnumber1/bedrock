// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The threads of a bedrock::BlockingPool as a state machine: when one starts,
// sleeps, is woken and ends. formal/README.md says what is modelled and what is
// not.
//
// A step is what a thread does while it holds the pool's lock, or one call that
// it makes without it. Each names its function in bedrock/blocking_pool.cc.
#ifndef BEDROCK_STATE_MACHINE_POOL_MACHINE_H_
#define BEDROCK_STATE_MACHINE_POOL_MACHINE_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/inlined_vector.h"
#include "absl/types/span.h"
#include "bedrock/state_machine/state_machine.h"

namespace bedrock {

class PoolMachine {
 public:
  // Works are submitted, and threads have names. A name is used again after its
  // thread's join.
  // chosen: 3, one that waits, one that it waits for, and one more.
  static constexpr size_t kWorks = 3;
  // chosen: 6, enough that no start waits for a name (NamesEnough).
  static constexpr size_t kThreads = 6;
  static constexpr uint8_t kNoThread = kThreads;

  // What the model has to find.
  enum class Mistake : uint8_t {
    kNone,
    kStartNone,
    kStartAfterTheCall,
    kForgetARefusal,
    kAllMayTimeOut,
    kWakeNobody,
    kEndWithoutAHandle,
    kCountNoWokenThread,
    kEndWithWork,
    kNoTimePasses,  // breaks Shrinks, a claim about the end
  };

  struct Options {
    // Each call but the last work's returns only once the last work has run or
    // is withdrawn, as a lock's does once the unlock's has.
    bool wait_for_last = false;
    // The system may refuse each thread but the first, or its umask.
    bool may_refuse = false;
    bool may_withdraw = false;
    // The pool may be destroyed.
    bool may_end = false;
    // A thread that may time out does so in the end.
    bool time_passes = false;
    Mistake mistake = Mistake::kNone;
  };

  enum class Work : uint8_t { kNew, kWaiting, kBegun, kDone, kWithdrawn };

  // Where a thread is.
  enum class At : uint8_t {
    kNone,     // before its start and after its join
    kBegins,   // until Run takes the lock
    kSleeps,   // idle_ counts it
    kWoken,    // but it has not looked for work yet
    kLooks,    // from the end of its call until it takes the lock again
    kStarts,   // it starts another
    kRecords,  // it has, and notes the other's handle
    kRefused,  // it could not, and notes that
    kCalls,    // it runs a work
    kLeaves,   // it is to end
    kJoins,    // it joins the one that ended before it
    kGone,     // it has ended, and nobody has joined it
  };

  // ~BlockingPool.
  enum class End : uint8_t {
    kNo,
    kWaits,  // for the threads
    kJoins,  // the last one
    kOver,
  };

  struct State {
    std::array<Work, kWorks> work = {};
    // waiting_: the works that no thread has.
    absl::InlinedVector<uint8_t, kWorks> queue;
    std::array<At, kThreads> at = {};
    // What each thread took.
    std::array<uint8_t, kThreads> has = {};
    // The thread that each started, or joins.
    std::array<uint8_t, kThreads> other = Nobody();
    // idle_free_ and idle_near_: the last to sleep is at the end.
    absl::InlinedVector<uint8_t, kThreads> idle;
    // coming_: threads that are started or woken, and have not looked since.
    size_t coming = 0;
    // threads_: those that have not left.
    size_t count = 0;
    // Whether each one's Worker::thread is set.
    std::array<bool, kThreads> handles = {};
    // ended_: the last thread that left, which nobody has joined.
    uint8_t last = kNoThread;
    End end = End::kNo;
    // The most threads that had a work at one time, for the claim FewThreads.
    size_t most = 0;

    friend bool operator==(const State &, const State &) = default;
    template <typename H>
    friend H AbslHashValue(H h, const State &state) {
      return H::combine(std::move(h), state.work, state.queue, state.at,
                        state.has, state.other, state.idle, state.coming,
                        state.count, state.handles, state.last, state.end,
                        state.most);
    }
  };

  explicit PoolMachine(const Options &options) : options_(options) {}

  static State Start();
  std::vector<MachineStep<State>> StepsFrom(const State &state) const;

  // What formal/README.md says that has to hold, for these options.
  MachineClaims<State> Claims() const;

 private:
  using Step = MachineStep<State>;
  using Steps = std::vector<Step>;

  static constexpr std::array<uint8_t, kThreads> Nobody() {
    std::array<uint8_t, kThreads> threads = {};
    threads.fill(kNoThread);
    return threads;
  }

  // The steps in `state`, each added to `steps`: of the pool's user,
  void AddSubmits(const State &state, uint8_t work, Steps &steps) const;
  void AddDestroy(const State &state, Steps &steps) const;
  // and of a thread, where State::at says that it is.
  void AddThreadSteps(const State &state, uint8_t thread, Steps &steps) const;
  void AddArrives(const State &state, uint8_t thread, Steps &steps) const;
  void AddStarts(const State &state, uint8_t thread, Steps &steps) const;
  void AddRecordRefusal(const State &state, uint8_t thread, Steps &steps) const;
  void AddReturn(const State &state, uint8_t thread, Steps &steps) const;
  void AddLeave(const State &state, uint8_t thread, Steps &steps) const;
  void AddTimeOut(const State &state, uint8_t thread, Steps &steps) const;

  void Look(State &state, uint8_t thread) const;
  void Begin(State &state, uint8_t thread) const;

  Options options_;
};

// The runs that hold of the pool, and how many states each has.
struct PoolRun {
  std::string_view name;
  PoolMachine::Options options;
  size_t states;
};
absl::Span<const PoolRun> PoolRuns();

}  // namespace bedrock

#endif  // BEDROCK_STATE_MACHINE_POOL_MACHINE_H_
