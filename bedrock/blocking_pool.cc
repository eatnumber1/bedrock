// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/blocking_pool.h"

#include <sched.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/log/log.h"
#include "absl/memory/memory.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/synchronization/mutex.h"
#include "absl/time/time.h"
#include "bedrock/syscalls.h"
#include "bedrock/thread.h"

namespace bedrock {
namespace {

// How long a thread sleeps before it ends. Nothing says that a thread will not
// be needed again, so this is a timeout, and only the cost depends on it: a
// thread that ends and starts again takes about 50 us of CPU, and one that
// sleeps about 34 KB (blocking_pool.md, "Why 10 seconds"). russ approved it on
// 2026-12-28: "Approve, with the timer".
constexpr absl::Duration kIdleTime = absl::Seconds(10);

}  // namespace

// A thread, and what wakes it. The pool's `mutex_` guards all of it.
struct BlockingPool::Worker {
  absl::CondVar wake;
  // Whether `coming_` counts it.
  bool coming = true;
  // Empty until the thread that started it has noted it here.
  std::optional<Thread> thread;
};

BlockingPool::BlockingPool(std::string name, absl::Status &started)
    : name_(std::move(name)) {
  StartAnother();
  absl::MutexLock lock(mutex_);
  mutex_.Await(absl::Condition(
      +[](const size_t *absl_nonnull coming) { return *coming == 0; },
      static_cast<const size_t *>(&coming_)));
  started = refusal_;
}

absl::StatusOr<absl_nonnull std::unique_ptr<BlockingPool>> BlockingPool::Create(
    std::string name) {
  absl::Status started = absl::OkStatus();
  absl_nonnull std::unique_ptr<BlockingPool> pool =
      absl::WrapUnique(new BlockingPool(std::move(name), started));
  if (!started.ok()) return started;
  return pool;
}

BlockingPool::~BlockingPool() {
  absl::MutexLock lock(mutex_);
  ending_ = true;
  while (!idle_.empty()) WakeLatest();
  mutex_.Await(absl::Condition(
      +[](const size_t *absl_nonnull threads) { return *threads == 0; },
      static_cast<const size_t *>(&threads_)));
}

void BlockingPool::Submit(Work &work) {
  absl::MutexLock lock(mutex_);
  waiting_.Add(work);
  if (!idle_.empty()) WakeLatest();
}

bool BlockingPool::Withdraw(Work &work) {
  absl::MutexLock lock(mutex_);
  return waiting_.Remove(work);
}

void BlockingPool::Run(absl_nonnull std::unique_ptr<Worker> worker) {
  // The umask is of the fs_struct, which threads share without this.
  absl::Status own_umask = syscalls::unshare(CLONE_FS);
  NoteStart(own_umask);
  if (own_umask.ok()) {
    while (std::optional<Taken> taken = Take(*worker)) {
      if (taken->starts_another) StartAnother();
      std::move(taken->call)();
    }
  }
  Leave(std::move(worker));
}

void BlockingPool::StartAnother() {
  auto new_worker = std::make_unique<Worker>();
  // Leave keeps it until `thread` is set.
  Worker &started = *new_worker;
  absl::StatusOr<Thread> thread = Thread::Start(
      {.name = name_}, [this, worker = std::move(new_worker)]() mutable {
        Run(std::move(worker));
      });
  if (!thread.ok()) {
    // First, because Create waits for `coming_` and then reads what this notes.
    NoteStart(thread.status());
    absl::MutexLock lock(mutex_);
    --coming_;
    --threads_;
    return;
  }
  absl::MutexLock lock(mutex_);
  started.thread.emplace(*std::move(thread));
}

std::optional<BlockingPool::Taken> BlockingPool::Take(Worker &worker) {
  absl::MutexLock lock(mutex_);
  Arrive(worker);
  Work *work = waiting_.Take();
  while (work == nullptr) {
    if (ending_ || !WaitUntilWoken(worker)) return std::nullopt;
    Arrive(worker);
    work = waiting_.Take();
  }
  // Somebody has to be there for what is submitted while the call blocks. One
  // start at a time: calls that return meanwhile take what waits, so there are
  // few threads for short calls.
  bool starts_another = idle_.empty() && coming_ == 0;
  if (starts_another) {
    ++coming_;
    ++threads_;
  }
  return Taken{.call = std::move(work->call_),
               .starts_another = starts_another};
}

bool BlockingPool::WaitUntilWoken(Worker &worker) {
  // The first to sleep is the last to be woken, so it stays the first of
  // `idle_`: with no timeout there, one thread always stays.
  absl::Duration longest = idle_.empty() ? absl::InfiniteDuration() : kIdleTime;
  idle_.push_back(&worker);
  bool timed_out = false;
  while (!worker.coming && !timed_out) {
    // cannot signal: that no work comes for a time. It bounds how long a thread
    // that nobody needs stays (russ, 2026-12-28: "Approve, with the timer").
    timed_out = worker.wake.WaitWithTimeout(&mutex_, longest);
  }
  if (worker.coming) return true;
  idle_.erase(absl::c_find(idle_, &worker));
  return false;
}

// The latest, so that threads that are not needed sleep long enough to end. One
// CondVar for all would wake the one that has slept longest.
void BlockingPool::WakeLatest() {
  Worker &worker = *idle_.back();
  idle_.pop_back();
  worker.coming = true;
  ++coming_;
  worker.wake.Signal();
}

void BlockingPool::Arrive(Worker &worker) {
  if (std::exchange(worker.coming, false)) --coming_;
}

void BlockingPool::NoteStart(const absl::Status &status) {
  bool was_ok = true;
  {
    absl::MutexLock lock(mutex_);
    was_ok = std::exchange(refusal_, status).ok();
  }
  // Only the first of several: each call that begins may bring another. Without
  // the lock, because a log may block, and so would Submit.
  if (was_ok && !status.ok()) {
    LOG(ERROR) << "Calls of the pool " << name_
               << " may wait for one another: it gets no more threads: "
               << status;
  }
}

void BlockingPool::Leave(absl_nonnull std::unique_ptr<Worker> worker) {
  absl_nullable std::unique_ptr<Worker> before;
  absl::MutexLock lock(mutex_);
  Arrive(*worker);
  mutex_.Await(absl::Condition(
      +[](std::optional<Thread> *absl_nonnull thread) {
        return thread->has_value();
      },
      &worker->thread));
  before = std::exchange(ended_, std::move(worker));
  --threads_;
}

}  // namespace bedrock
