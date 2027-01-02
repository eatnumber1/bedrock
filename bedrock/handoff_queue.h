// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Hands what one thread makes to a slower one. The fast one never waits: what
// finds the queue full is counted, and lost.
//
// There is no lock, so the fast thread can have a real-time priority: with one
// it would wait for the other, which any program on the machine can hold up.
// formal/handoff_queue.tla is the model of its order of steps.
#ifndef BEDROCK_HANDOFF_QUEUE_H_
#define BEDROCK_HANDOFF_QUEUE_H_

#include <sys/poll.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/container/fixed_array.h"
#include "absl/memory/memory.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "bedrock/fd.h"
#include "bedrock/syscalls.h"

namespace bedrock {

// The items are made with the queue, and each is used again for what comes
// later in its place.
template <typename T>
class HandoffQueue {
 public:
  // With room for `size` items, more than 0.
  static absl::StatusOr<absl_nonnull std::unique_ptr<HandoffQueue>> Create(
      size_t size) {
    ASSIGN_OR_RETURN(FileDescriptor changed, syscalls::eventfd(0));
    return absl::WrapUnique(new HandoffQueue(size, std::move(changed)));
  }

  // For the fast thread. The next item to fill, which Push then hands over.
  // Null, and one more is lost, if the queue is full.
  T *absl_nullable Free() ABSL_ATTRIBUTE_LIFETIME_BOUND {
    size_t pushed = pushed_.load(std::memory_order_relaxed);
    // Acquire: the other thread is done with what it popped.
    if (pushed - popped_.load(std::memory_order_acquire) == items_.size()) {
      lost_.fetch_add(1, std::memory_order_relaxed);
      return nullptr;
    }
    return &items_.at(pushed % items_.size());
  }
  absl::Status Push() {
    // Release: whoever sees the new number sees the item.
    pushed_.fetch_add(1, std::memory_order_release);
    return syscalls::eventfd_write(changed_, 1);
  }
  // No item comes after this.
  absl::Status Close() {
    closed_.store(true, std::memory_order_release);
    return syscalls::eventfd_write(changed_, 1);
  }

  // For the other thread. The oldest item, which stays until Pop. Null if the
  // queue is empty.
  const T *absl_nullable Oldest() const ABSL_ATTRIBUTE_LIFETIME_BOUND {
    size_t popped = popped_.load(std::memory_order_relaxed);
    if (popped == pushed_.load(std::memory_order_acquire)) return nullptr;
    return &items_.at(popped % items_.size());
  }
  void Pop() { popped_.fetch_add(1, std::memory_order_release); }
  // How many were lost since the last call.
  uint32_t TakeLost() { return lost_.exchange(0, std::memory_order_relaxed); }
  // Waits until there may be an item, or the queue was closed.
  absl::Status Wait() {
    // The read itself doesn't wait.
    std::array<syscalls::PollEntry, 1> entries = {
        {{.fd = changed_, .events = POLLIN}}};
    RETURN_IF_ERROR(syscalls::poll(entries, absl::InfiniteDuration()).status());
    return syscalls::eventfd_read(changed_).status();
  }
  // Whether it was closed. What was pushed before is in the queue then.
  bool IsClosed() const { return closed_.load(std::memory_order_acquire); }

 private:
  HandoffQueue(size_t size, FileDescriptor changed)
      : items_(size), changed_(std::move(changed)) {}

  absl::FixedArray<T> items_;
  // How many were ever pushed, and popped. Each is written by one thread.
  std::atomic<size_t> pushed_ = 0;
  std::atomic<size_t> popped_ = 0;
  std::atomic<uint32_t> lost_ = 0;
  std::atomic<bool> closed_ = false;
  // An eventfd(2): not 0 since the last Wait if anything was pushed or the
  // queue was closed.
  FileDescriptor changed_;
};

}  // namespace bedrock

#endif  // BEDROCK_HANDOFF_QUEUE_H_
