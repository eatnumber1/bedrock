// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/blocking_pool.h"

#include <sched.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/log/log.h"
#include "absl/memory/memory.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/synchronization/mutex.h"
#include "absl/time/time.h"
#include "absl/types/optional_ref.h"
#include "bedrock/cpu_set.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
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

BlockingPool::BlockingPool(std::string name, absl::Status &started)
    : name_(std::move(name)) {
  StartAnother(std::nullopt);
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
  while (WakeOne(kNoCpu)) {
  }
  mutex_.Await(absl::Condition(
      +[](const size_t *absl_nonnull threads) { return *threads == 0; },
      static_cast<const size_t *>(&threads_)));
}

void BlockingPool::Submit(Work &work) {
  work.cpu_ = kNoCpu;
  Add(work);
}

void BlockingPool::SubmitNear(Work &work) {
  work.cpu_ = syscalls::sched_getcpu();
  Add(work);
}

void BlockingPool::Add(Work &work) {
  absl::MutexLock lock(mutex_);
  waiting_.Add(work);
  WakeOne(work.cpu_);
}

bool BlockingPool::WakeOne(int cpu) {
  Worker *worker = TakeBestFor(cpu);
  if (worker == nullptr) return false;
  --idle_;
  worker->coming = true;
  ++coming_;
  worker->wake.Signal();
  return true;
}

// Of those that are free to run anywhere the latest to sleep, so that threads
// that are not needed sleep long enough to end. One CondVar for all would wake
// the one that has slept longest.
BlockingPool::Worker *absl_nullable BlockingPool::TakeBestFor(int cpu) {
  if (auto near = near_.find(cpu);
      near != near_.end() && idle_near_.Remove(*near->second)) {
    return near->second;
  }
  Worker *latest = idle_free_.TakeLast();
  return latest != nullptr ? latest : idle_near_.TakeLast();
}

BlockingPool::Workers &BlockingPool::IdleLike(const Worker &worker) {
  return worker.cpu == kNoCpu ? idle_free_ : idle_near_;
}

bool BlockingPool::Withdraw(Work &work) {
  absl::MutexLock lock(mutex_);
  return waiting_.Remove(work);
}

// With threads, one that begins a call leaves another asleep or on its way, and
// Add wakes one that sleeps.
bool BlockingPool::LacksThreads() {
  absl::MutexLock lock(mutex_);
  return !waiting_.empty() && coming_ == 0;
}

void BlockingPool::Run(absl_nonnull std::unique_ptr<Worker> worker) {
  // The umask is of the fs_struct, which threads share without this.
  absl::Status own_umask = syscalls::unshare(CLONE_FS);
  NoteStart(own_umask);
  if (own_umask.ok()) {
    while (std::optional<Taken> taken = Take(*worker)) {
      // First of all, because a thread that it starts, or a program that the
      // call does, may run where it may.
      if (worker->unbound.has_value() &&
          syscalls::sched_setaffinity(0, *worker->unbound).ok()) {
        worker->unbound.reset();
      }
      if (taken->starts_another) StartAnother(worker->unbound);
      std::move(taken->call)();
      // While the thread is still free: the end of what the call held may be
      // slow, or start a thread, as the call may.
      taken.reset();
      BindNearCaller(*worker);
    }
  }
  Leave(std::move(worker));
}

// The kernel wakes a thread on another idle CPU while its waker still runs,
// unless the thread may run on the waker's alone.
void BlockingPool::BindNearCaller(Worker &worker) {
  int cpu = kNoCpu;
  {
    absl::MutexLock lock(mutex_);
    worker.call = 0;
    if (!waiting_.empty()) return;
    ClaimCallersCpu(worker);
    cpu = worker.cpu;
  }
  if (cpu == kNoCpu) return;
  cpu_set_t near = CpuSetOf(cpu);
  absl::StatusOr<cpu_set_t> unbound = syscalls::sched_getaffinity(0);
  // Where it may not run there, it stays as it is.
  if (unbound.ok() && HaveACpuInCommon(*unbound, near) &&
      syscalls::sched_setaffinity(0, near).ok()) {
    // The first, if the thread could not free itself since.
    worker.unbound = worker.unbound.value_or(*unbound);
  }
}

// Only one thread for a CPU, or a burst of calls from there would bind many,
// and they would then share it. A thread keeps its CPU during its call, but
// loses it to one that began and ended a call meanwhile: the call may take for
// ever, as that for a lock.
void BlockingPool::ClaimCallersCpu(Worker &worker) {
  int cpu = worker.callers_cpu;
  if (cpu == kNoCpu || cpu == worker.cpu) return;
  if (auto near = near_.find(cpu); near != near_.end()) {
    Worker &there = *near->second;
    if (worker.call_there == 0 || there.call != worker.call_there) return;
    GiveUpCpu(there);
  }
  GiveUpCpu(worker);
  near_.emplace(cpu, &worker);
  worker.cpu = cpu;
}

void BlockingPool::GiveUpCpu(Worker &worker) {
  if (worker.cpu != kNoCpu) near_.erase(worker.cpu);
  worker.cpu = kNoCpu;
}

void BlockingPool::StartAnother(absl::optional_ref<const cpu_set_t> unbound) {
  auto new_worker = std::make_unique<Worker>();
  // It frees itself, where the caller could not.
  new_worker->unbound = unbound.as_optional();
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
  bool starts_another = idle_ == 0 && coming_ == 0;
  if (starts_another) {
    ++coming_;
    ++threads_;
  }
  worker.call = ++calls_;
  worker.callers_cpu = work->cpu_;
  auto near = near_.find(work->cpu_);
  worker.call_there = near != near_.end() ? near->second->call : 0;
  return Taken{.call = std::move(work->call_),
               .starts_another = starts_another};
}

bool BlockingPool::WaitUntilWoken(Worker &worker) {
  // Nobody changes `worker.cpu` while it sleeps, so its list stays the same.
  IdleLike(worker).Add(worker);
  ++idle_;
  bool timed_out = false;
  while (!worker.coming) {
    // One thread stays: the only one that sleeps, whatever the others do.
    bool only = idle_ == 1;
    if (timed_out && !only) {
      IdleLike(worker).Remove(worker);
      --idle_;
      return false;
    }
    // cannot signal: that no work comes for a time. It bounds how long a thread
    // that nobody needs stays (russ, 2026-12-28: "Approve, with the timer").
    timed_out = worker.wake.WaitWithTimeout(
        &mutex_, only ? absl::InfiniteDuration() : kIdleTime);
  }
  return true;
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
  GiveUpCpu(*worker);
  mutex_.Await(absl::Condition(
      +[](std::optional<Thread> *absl_nonnull thread) {
        return thread->has_value();
      },
      &worker->thread));
  before = std::exchange(ended_, std::move(worker));
  --threads_;
}

}  // namespace bedrock
