// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Threads for calls that block, as many as there are such calls.
//
//   ASSIGN_OR_RETURN(std::unique_ptr<BlockingPool> pool,
//                    BlockingPool::Create("blocking"));
//   BlockingPool::Work work([&] { ... a call that may block ... });
//   pool->Submit(work);
//
// blocking_pool.md has the design and its reasons, and formal/blocking_pool.tla
// a model of the threads: who changes when one starts, sleeps, is woken or ends
// changes the model too.
#ifndef BEDROCK_BLOCKING_POOL_H_
#define BEDROCK_BLOCKING_POOL_H_

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/base/thread_annotations.h"
#include "absl/functional/any_invocable.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/intrusive_list.h"

namespace bedrock {

// clang's -Wthread-safety-negative reads `!mutex_` in an annotation through an
// operator! that answers the mutex itself, which absl::Mutex lacks (clang's
// thread safety analysis documentation, "Negative capabilities").
inline const absl::Mutex &operator!(const absl::Mutex &mutex) {
  // The analysis wants the mutex itself back, not a copy.
  // NOLINTNEXTLINE(bugprone-return-const-ref-from-parameter)
  return mutex;
}

// While the system gives it threads, no call waits for another to return: a
// call may wait for one that is submitted after it. It ends threads that have
// had nothing to do for a while. Apart from those that are ending, it has at
// most one thread more than were busy at one time: a thread is busy from when
// it takes a call until it comes back for the next.
//
// Where the system refuses a thread (EAGAIN at a limit such as systemd's
// TasksMax), calls wait for the threads that there are. The pool logs that, and
// tries again whenever a thread begins a call.
class BlockingPool {
 public:
  // One call. It stays where it is from Submit until the call begins or
  // Withdraw has taken it back.
  class Work {
   public:
    // Allocates nothing when `call` holds two pointers or less.
    explicit Work(absl::AnyInvocable<void() &&> call)
        : call_(std::move(call)) {}
    Work(const Work &) = delete;
    Work &operator=(const Work &) = delete;
    Work(Work &&) = delete;
    Work &operator=(Work &&) = delete;
    ~Work() = default;

   private:
    friend class BlockingPool;

    absl::AnyInvocable<void() &&> call_;
    ListLinks<Work> links_;
  };

  // `name` is what debuggers call the threads, 15 bytes at most.
  //
  // Each thread has a umask, a current directory and a root of its own. The
  // calls before may have changed them, so one that depends on them sets them.
  // Whatever else belongs to a thread, such as its signal mask or its
  // filesystem uid, a call leaves as it was: threads that it starts have it
  // too.
  static absl::StatusOr<absl_nonnull std::unique_ptr<BlockingPool>> Create(
      std::string name);
  BlockingPool(const BlockingPool &) = delete;
  BlockingPool &operator=(const BlockingPool &) = delete;
  BlockingPool(BlockingPool &&) = delete;
  BlockingPool &operator=(BlockingPool &&) = delete;
  // Waits until everything that was submitted has run. Nothing is submitted or
  // withdrawn any more.
  ~BlockingPool();

  // Has a thread make the call of `work`, which may be gone as soon as the call
  // begins. Takes a lock that is never held in a call of the kernel's but the
  // one that wakes a thread, and starts no thread.
  void Submit(Work &work) ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);

  // Takes `work` back. False when its call has begun, or was never submitted.
  bool Withdraw(Work &work) ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);

 private:
  struct Worker;
  // What a thread is to do next.
  struct Taken {
    absl::AnyInvocable<void() &&> call;
    // Whether to start another thread before the call.
    bool starts_another = false;
  };

  // Starts the first thread. `started` says how that went.
  BlockingPool(std::string name, absl::Status &started);

  // What each thread does.
  void Run(absl_nonnull std::unique_ptr<Worker> worker)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);
  // Starts a thread that `coming_` and `threads_` count already.
  void StartAnother() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);
  // Waits for work. Empty when the thread is to end.
  std::optional<Taken> Take(Worker &worker)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);
  // Waits for WakeLatest. False when the thread has slept for long enough to
  // end.
  bool WaitUntilWoken(Worker &worker) ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_);
  void WakeLatest() ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_);
  // `worker` is no longer on its way, if it was.
  void Arrive(Worker &worker) ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_);
  void NoteStart(const absl::Status &status)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);
  // The last that a thread does. It joins the one that did so before it.
  void Leave(absl_nonnull std::unique_ptr<Worker> worker)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);

  const std::string name_;
  absl::Mutex mutex_;
  // What no thread has begun.
  IntrusiveList<Work, &Work::links_> waiting_ ABSL_GUARDED_BY(mutex_);
  // The threads that sleep, the last to do so at the end.
  std::vector<Worker *absl_nonnull> idle_ ABSL_GUARDED_BY(mutex_);
  // How many threads are started or woken and have not looked for work since.
  // At first that is the one that the constructor starts.
  size_t coming_ ABSL_GUARDED_BY(mutex_) = 1;
  // How many have not left, with those that are being started.
  size_t threads_ ABSL_GUARDED_BY(mutex_) = 1;
  // How the last start went.
  absl::Status refusal_ ABSL_GUARDED_BY(mutex_);
  bool ending_ ABSL_GUARDED_BY(mutex_) = false;
  // The last thread that left. Its end is that of the last thread, which it
  // waits for, so it is the last member: a thread that leaves unlocks `mutex_`.
  absl_nullable std::unique_ptr<Worker> ended_ ABSL_GUARDED_BY(mutex_);
};

}  // namespace bedrock

#endif  // BEDROCK_BLOCKING_POOL_H_
