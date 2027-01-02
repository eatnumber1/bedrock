// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The number of a database's newest state, for the connections of one program:
// the writer says with it when a commit can be seen, and a reader learns from
// it whether the state that it has is still the newest.
#ifndef BEDROCK_SQLITE_STATE_NUMBER_H_
#define BEDROCK_SQLITE_STATE_NUMBER_H_

#include <atomic>
#include <cstdint>

#include "absl/base/optimization.h"

namespace bedrock::sqlite3 {

// A std::atomic with names that a stand-in for it can have too.
class AtomicNumber {
 public:
  explicit AtomicNumber(uint64_t first) : value_(first) {}

  uint64_t Load(std::memory_order order) const { return value_.load(order); }
  void Store(uint64_t value, std::memory_order order) {
    value_.store(value, order);
  }
  uint64_t FetchAdd(uint64_t more, std::memory_order order) {
    return value_.fetch_add(more, order);
  }

 private:
  std::atomic<uint64_t> value_;
};

// The number only rises. It is even while no commit is being shown, and is then
// the number of one state. It is odd from before a commit can be seen until
// after it can.

// A reader loads it, takes a snapshot, and loads it again. If both are the same
// even number, the snapshot is the state of that number: who sees the next
// state also sees that the number was odd before it, and who sees the number
// also sees the commit before it. Any other snapshot gets a number of its own,
// which is odd. `Atomic` is an AtomicNumber, and a stand-in for it where this
// is proved.
template <typename Atomic>
class StateNumberOf {
 public:
  // Of no state: no snapshot has it, and it is never the newest.
  static constexpr uint64_t kNone = 1;

  // The writer's, before a commit can be seen, once or more often.
  void BeforeShown() {
    uint64_t now = now_.Load(std::memory_order_relaxed);
    if (now % 2 == 0) now_.Store(now + 1, std::memory_order_release);
  }

  // The writer's, once the commit can be seen or has failed.
  void AfterShown() {
    uint64_t now = now_.Load(std::memory_order_relaxed);
    if (now % 2 != 0) now_.Store(now + 1, std::memory_order_release);
  }

  // A reader's, before its snapshot.
  uint64_t Now() const { return now_.Load(std::memory_order_acquire); }

  // The number of a snapshot that was taken after Now() gave `before`.
  uint64_t OfSnapshot(uint64_t before) {
    return IsNewest(before) ? before : Alone();
  }

  // Whether the snapshot with this number still is the newest state. One whose
  // number is its own may be, and nobody can tell.
  bool IsNewest(uint64_t number) const {
    return number % 2 == 0 && Now() == number;
  }

  // A number that no other snapshot has.
  uint64_t Alone() { return alone_.FetchAdd(2, std::memory_order_relaxed); }

 private:
  // In cache lines of their own: each read loads the first.
  ABSL_CACHELINE_ALIGNED Atomic now_{0};
  ABSL_CACHELINE_ALIGNED Atomic alone_{kNone + 2};
};

class StateNumber final : public StateNumberOf<AtomicNumber> {};

}  // namespace bedrock::sqlite3

#endif  // BEDROCK_SQLITE_STATE_NUMBER_H_
