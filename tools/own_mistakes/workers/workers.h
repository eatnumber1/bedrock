// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// How many test files own_mistakes judges at once on a machine, each by a
// Bazel server of its own. Proved (workers_test.cc).
#ifndef BEDROCK_TOOLS_OWN_MISTAKES_WORKERS_WORKERS_H_
#define BEDROCK_TOOLS_OWN_MISTAKES_WORKERS_WORKERS_H_

#include <algorithm>
#include <cstdint>

namespace bedrock {

// chosen: a batch of changes has about four test files.
inline constexpr uint32_t kMostWorkers = 4;

// chosen: 4 GiB for each server beside the first: a server held 0.8 GiB on
// dircachefs on 2027-01-01, and dircachefs lets its heap grow to 3 GiB.
inline constexpr uint64_t kWorkerKb = uint64_t{1} << 22;

// On a machine with `cpus`, of which `busy` are taken, and `available_kb` of
// memory for new programs: one, and more as far as each has a CPU that is not
// taken and each but the first its memory, up to kMostWorkers.
inline uint32_t WorkersFor(uint32_t cpus, uint32_t busy,
                           uint64_t available_kb) {
  uint32_t idle = cpus > busy ? cpus - busy : 0;
  uint32_t workers = std::min(kMostWorkers, idle);
  uint64_t fit = 1 + (available_kb / kWorkerKb);
  if (fit < workers) workers = static_cast<uint32_t>(fit);
  return std::max(workers, uint32_t{1});
}

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_OWN_MISTAKES_WORKERS_WORKERS_H_
