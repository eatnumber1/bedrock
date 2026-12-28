// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/compute_queue.h"

#include <cstdint>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/functional/any_invocable.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/blocking_pool.h"
#include "bedrock/compute_line.h"

namespace bedrock {

ComputeQueue::~ComputeQueue() {
  absl::MutexLock lock(mutex_);
  // Something runs for as long as something waits.
  mutex_.Await(absl::Condition(
      +[](const ComputeLine *absl_nonnull line) {
        return line->running() == 0;
      },
      static_cast<const ComputeLine *>(&line_)));
}

void ComputeQueue::Submit(Task &task) {
  task.queue_ = this;
  absl::MutexLock lock(mutex_);
  line_.Add(task);
  // No other can start: there was no room for those that waited.
  if (Task *next = Next()) pool_.Submit(next->work_);
}

bool ComputeQueue::Withdraw(Task &task) {
  absl::MutexLock lock(mutex_);
  if (!line_.Remove(task)) {
    // The pool may have it, and no thread yet.
    if (!pool_.Withdraw(task.work_)) return false;
    line_.Finish(task.bytes);
  }
  // It may have been what the others waited for.
  StartAll();
  return true;
}

void ComputeQueue::StartAll() {
  while (Task *next = Next()) pool_.Submit(next->work_);
}

void ComputeQueue::Run(Task *absl_nullable task) {
  while (task != nullptr) {
    uint64_t bytes = task->bytes;
    // From here on `task` may be gone.
    std::exchange(task->call_, nullptr)();
    absl::MutexLock lock(mutex_);
    line_.Finish(bytes);
    // This may be the only thread, and others wait for it.
    task = pool_.LacksThreads() ? nullptr : Next();
    StartAll();
  }
}

}  // namespace bedrock
