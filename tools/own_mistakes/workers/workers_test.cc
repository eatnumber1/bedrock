// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// How many files are judged at once (workers.h), proved for every machine: one
// at the least, and otherwise the most that has a CPU and the memory for each.
#include "tools/own_mistakes/workers/workers.h"

#include <cstdint>

#include "bedrock/proof/proved_test.h"

namespace bedrock {
namespace {

PROOF(WorkersForTest, AskedOfEveryMachine) {
  uint32_t cpus = Any32("cpus");
  uint32_t busy = Any32("busy");
  uint64_t available_kb = Any64("available_kb");
  uint32_t workers = WorkersFor(cpus, busy, available_kb);
  // Whether `count` have room, said of sums, which cannot wrap in 64 bits.
  auto has_room = [&](uint64_t count) {
    return count <= kMostWorkers && busy + count <= cpus &&
           (count - 1) * kWorkerKb <= available_kb;
  };

  EXPECT_TRUE(workers >= 1 && workers <= kMostWorkers);
  EXPECT_TRUE(workers == 1 || has_room(workers));
  EXPECT_FALSE(has_room(uint64_t{workers} + 1));
  SOMETIMES(workers == 1 && busy < cpus);
  SOMETIMES(workers == kMostWorkers);
  SOMETIMES(workers == 2 && cpus - busy > 2);
}

}  // namespace
}  // namespace bedrock
