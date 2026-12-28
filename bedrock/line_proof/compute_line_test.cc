// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/compute_line.h"

#include <array>
#include <cstddef>
#include <cstdint>

#include "bedrock/proof/proved_test.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using Entry = ComputeLine::Entry;

constexpr uint32_t kWaiting = 2;
// An urgency, or that there is no such task.
constexpr uint32_t kKinds = kUrgencies + 1;
// None, one, and one after another.
constexpr uint32_t kRuns = 3;
// Those whose memory is added up.
constexpr uint32_t kAdded = 3;

// What a run knows nothing of.
struct Unknown {
  ComputeLimits limits;
  std::array<uint64_t, 2> run_bytes;
  std::array<uint64_t, kWaiting> waiting_bytes;
};

// What runs, as the test counts it.
struct Running {
  size_t tasks = 0;
  uint64_t bytes = 0;
};

// Whether `next`, the first in line, should start.
bool ShouldStart(const Unknown &unknown, const Running &running,
                 const Entry &next) {
  if (running.tasks == 0) return true;
  const ComputeLimit &limit =
      unknown.limits.at(static_cast<size_t>(next.urgency));
  uint64_t together = running.bytes + next.bytes;
  bool overflows = together < next.bytes;
  return running.tasks < limit.tasks && !overflows && together <= limit.bytes;
}

// `run` says what runs, and `kinds` what waits, in the order in which it came.
[[gnu::noinline]] void Step(const Unknown &unknown, uint32_t run,
                            const std::array<uint32_t, kWaiting> &kinds) {
  ComputeLine line(unknown.limits);
  Running running;
  std::array<Entry, 2> runs = {};
  for (uint32_t i = 0; i < run; ++i) {
    if (running.tasks > 0) line.Finish(running.bytes);
    runs.at(i).bytes = unknown.run_bytes.at(i);
    line.Add(runs.at(i));
    bool alone_starts = line.Start() == &runs.at(i);
    EXPECT_TRUE(alone_starts);
    if (!alone_starts) return;
    running = {.tasks = 1, .bytes = runs.at(i).bytes};
  }

  std::array<Entry, kWaiting> waiting = {};
  Entry *first = nullptr;
  for (uint32_t i = 0; i < kWaiting; ++i) {
    if (kinds.at(i) == kUrgencies) continue;
    Entry &entry = waiting.at(i);
    entry.urgency = static_cast<Urgency>(kinds.at(i));
    entry.bytes = unknown.waiting_bytes.at(i);
    line.Add(entry);
    if (first == nullptr || entry.urgency < first->urgency) first = &entry;
  }
  bool starts = first != nullptr && ShouldStart(unknown, running, *first);
  Entry *expected = starts ? first : nullptr;

  Entry *started = line.Start();
  EXPECT_TRUE(started == expected);
  EXPECT_EQ(line.running(), running.tasks + (starts ? 1 : 0));
  SOMETIMES(started != nullptr && running.tasks == 0);
  SOMETIMES(started != nullptr && running.tasks > 0);
  SOMETIMES(started == nullptr && first != nullptr);
}

// a == b, which the compiler does not learn from: it would put the unknown one
// for the known one in what depends on the answer.
[[clang::optnone, gnu::noinline]] bool Same(uint32_t a, uint32_t b) {
  return a == b;
}

// Whatever the limits are and however much each task takes, for one that runs,
// after another or not, and two that wait.
//
// Not covered: more of them. Those that run are a count and a sum, which are
// compared with limits that may be anything. Of those that wait only the first
// of each list is looked at, which
// bedrock/list_proof/intrusive_list_test.cc proves to be the oldest.
//
// The loop gives crux an order of tasks that is known, where it would otherwise
// carry every pointer as a choice.
PROVED_TEST(ComputeLineTest, TheMostUrgentStartsIfThereIsRoom) {
  constexpr uint32_t kOrders = kRuns * kKinds * kKinds;
  uint32_t any_order = Any32UpTo("order", kOrders - 1);
  Unknown unknown = {
      .limits =
          {ComputeLimit{.tasks = Any64("tasks_0"), .bytes = Any64("bytes_0")},
           ComputeLimit{.tasks = Any64("tasks_1"), .bytes = Any64("bytes_1")},
           ComputeLimit{.tasks = Any64("tasks_2"), .bytes = Any64("bytes_2")}},
      .run_bytes = {Any64("first"), Any64("second")},
      .waiting_bytes = {Any64("third"), Any64("fourth")}};
  for (uint32_t order = 0; order < kOrders; ++order) {
    if (!Same(order, any_order)) continue;
    uint32_t kinds = order % (kKinds * kKinds);
    Step(unknown, order / kKinds / kKinds, {kinds / kKinds, kinds % kKinds});
    return;
  }
}

// Adds a task to `line`, where nothing waits, and has it start if it should.
[[gnu::noinline]] bool Adds(ComputeLine &line, const Unknown &unknown,
                            Running &running, Entry &entry) {
  bool should_start = ShouldStart(unknown, running, entry);
  line.Add(entry);
  bool starts = line.Start() == &entry;
  EXPECT_TRUE(starts == should_start);
  if (!starts || !should_start) return false;
  ++running.tasks;
  running.bytes += entry.bytes;
  return true;
}

// Three tasks, the first of which ends before the last comes, or does not.
[[gnu::noinline]] void AddThree(const Unknown &unknown,
                                const std::array<uint64_t, kAdded> &bytes,
                                bool first_ends) {
  ComputeLine line(unknown.limits);
  Running running;
  std::array<Entry, kAdded> entries = {};
  for (uint32_t i = 0; i < entries.size(); ++i) {
    entries.at(i).bytes = bytes.at(i);
    if (i == kAdded - 1 && first_ends) {
      line.Finish(bytes.at(0));
      --running.tasks;
      running.bytes -= bytes.at(0);
    }
    if (!Adds(line, unknown, running, entries.at(i))) return;
  }
  SOMETIMES(running.tasks == 2);
  SOMETIMES(running.tasks == 3);
}

// Whatever the limit is, and their memory up to 4 GiB each: crux did not end in
// 4 minutes with 64 bits. The proof above has sums that are too large. Not
// covered: tasks of different urgencies, which the count and the sum know
// nothing of, and a fourth.
PROVED_TEST(ComputeLineTest, TheMemoryOfAllThatRunIsAddedUp) {
  Unknown unknown = {};
  unknown.limits.front() = {.tasks = Any64("tasks"), .bytes = Any64("bytes")};
  std::array<uint64_t, kAdded> bytes = {Any32("first"), Any32("second"),
                                        Any32("third")};
  uint32_t first_ends = Any32UpTo("first_ends", 1);
  for (uint32_t ends = 0; ends < 2; ++ends) {
    if (!Same(ends, first_ends)) continue;
    AddThree(unknown, bytes, ends == 1);
    return;
  }
}

}  // namespace
}  // namespace bedrock
