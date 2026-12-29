// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_COMPUTE_LINE_H_
#define BEDROCK_COMPUTE_LINE_H_

#include <array>
#include <cstddef>
#include <cstdint>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "bedrock/intrusive_list.h"

namespace bedrock {

// How soon the result of a task is needed, the soonest first.
enum class Urgency : uint8_t {
  kAwaited,     // somebody waits for it, as for a read
  kAhead,       // somebody may soon, as for what comes after that
  kBackground,  // nobody does, as for packing
};
// How many values Urgency has.
inline constexpr size_t kUrgencies = 3;

// What may run together: tasks, and bytes of memory that they say they take.
struct ComputeLimit {
  size_t tasks;
  uint64_t bytes;
};
// For each urgency, what may run once a task of it has started, whatever the
// others' urgency is. So a smaller limit for the less urgent leaves room for
// the more urgent.
using ComputeLimits = std::array<ComputeLimit, kUrgencies>;

// The tasks of a ComputeQueue that wait, and which of them may start. It has no
// lock and no thread: bedrock/line_proof proves it, for any tasks and limits.
class ComputeLine {
 public:
  struct Entry {
    Urgency urgency = Urgency::kAwaited;
    uint64_t bytes = 0;
    ListLinks<Entry> links = {};
  };

  explicit ComputeLine(const ComputeLimits &limits) : limits_(limits) {}

  // `entry` is not in the line.
  void Add(Entry &entry) { WaitingLike(entry).Add(entry); }
  // Takes back one that waits. False when it does not.
  bool Remove(Entry &entry) { return WaitingLike(entry).Remove(entry); }

  // Takes the next out if it may start now, and counts it as running. The next
  // is the first to come of the most urgent. If there is no room for it, none
  // starts, or small tasks would keep a large one waiting for ever. One that is
  // larger than its limit starts when nothing runs.
  Entry *absl_nullable Start();
  // One that took `bytes` runs no more.
  void Finish(uint64_t bytes);

  size_t running() const { return running_.tasks; }

 private:
  using List = IntrusiveList<Entry, &Entry::links>;

  List &WaitingLike(const Entry &entry) ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return waiting_.at(static_cast<size_t>(entry.urgency));
  }
  bool HasMemoryFor(uint64_t bytes, uint64_t limit) const;
  bool HasRoomFor(const Entry &entry) const;

  ComputeLimits limits_;
  std::array<List, kUrgencies> waiting_;
  ComputeLimit running_ = {.tasks = 0, .bytes = 0};
};

}  // namespace bedrock

#endif  // BEDROCK_COMPUTE_LINE_H_
