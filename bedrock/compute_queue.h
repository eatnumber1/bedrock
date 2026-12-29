// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tasks that compute, on the threads of a BlockingPool, no more at a time than
// there are cores and memory for:
//
//   ComputeQueue queue(*pool, limits);
//   ComputeQueue::Task task(Urgency::kBackground, bytes, [&] { ... });
//   queue.Submit(task);
//
// formal/compute_queue.tla is a model of it: who changes when a task starts
// changes the model too.
#ifndef BEDROCK_COMPUTE_QUEUE_H_
#define BEDROCK_COMPUTE_QUEUE_H_

#include <cstdint>
#include <utility>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/base/thread_annotations.h"
#include "absl/functional/any_invocable.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/blocking_pool.h"
#include "bedrock/compute_line.h"

namespace bedrock {

// A BlockingPool alone starts a thread for each call that waits, which is wrong
// for calls that use a core.
//
// The next task to start is the first to come of the most urgent that wait. A
// task that runs is never interrupted, so the limits of the less urgent
// (ComputeLimits) are what keeps room for the more urgent, and a less urgent
// one may wait for as long as more urgent ones keep coming.
//
// A task must not wait for another of the same queue, which may wait for the
// room that this one has.
class ComputeQueue {
 public:
  // One task. It stays where it is from Submit until its call has begun, as
  // only the call itself can tell, or Withdraw has taken it back.
  class Task : private ComputeLine::Entry {
   public:
    // `memory` is how many bytes the call takes, as far as it is known. Of
    // `call`, see BlockingPool::Work. What it holds is gone before the room
    // that it took is given to others.
    Task(Urgency how_soon, uint64_t memory, absl::AnyInvocable<void() &&> call)
        : Entry{.urgency = how_soon, .bytes = memory}, call_(std::move(call)) {}
    Task(const Task &) = delete;
    Task &operator=(const Task &) = delete;
    Task(Task &&) = delete;
    Task &operator=(Task &&) = delete;
    ~Task() = default;

   private:
    friend class ComputeQueue;

    absl::AnyInvocable<void() &&> call_;
    // Null until it is submitted.
    ComputeQueue *absl_nullable queue_ = nullptr;
    // What the pool gets of it.
    BlockingPool::Work work_{[this] { queue_->Run(this); }};
  };

  // `pool` outlives it.
  ComputeQueue(BlockingPool &pool ABSL_ATTRIBUTE_LIFETIME_BOUND,
               const ComputeLimits &limits)
      : pool_(pool), line_(limits) {}
  ComputeQueue(const ComputeQueue &) = delete;
  ComputeQueue &operator=(const ComputeQueue &) = delete;
  ComputeQueue(ComputeQueue &&) = delete;
  ComputeQueue &operator=(ComputeQueue &&) = delete;
  // Waits until everything that was submitted has run. Nothing is submitted or
  // withdrawn any more.
  ~ComputeQueue();

  // Has a thread of the pool make the call of `task` when there is room. Takes
  // a lock that is held for no calls but those of BlockingPool's functions.
  void Submit(Task &task) ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);

  // Takes `task` back. False when it was never submitted, or its call has begun
  // or is about to: the task still stays then.
  // A call that has begun runs to its end: it looks at a flag of its own if it
  // is to stop early.
  bool Withdraw(Task &task) ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);

 private:
  // The next task that may start, or null.
  Task *absl_nullable Next() ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_) {
    return static_cast<Task *>(line_.Start());
  }
  // Gives the pool every task that may start.
  void StartAll() ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_);
  // Makes the call of `task`, and then of others while there are any that may
  // start: the thread is there, and warm. Where the pool lacks threads, it
  // gives them to the pool instead.
  void Run(Task *absl_nullable task) ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);

  BlockingPool &pool_;
  absl::Mutex mutex_;
  ComputeLine line_ ABSL_GUARDED_BY(mutex_);
};

}  // namespace bedrock

#endif  // BEDROCK_COMPUTE_QUEUE_H_
