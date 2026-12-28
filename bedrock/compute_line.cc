// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/compute_line.h"

#include <cstddef>
#include <cstdint>

#include "absl/base/nullability.h"

namespace bedrock {

bool ComputeLine::HasMemoryFor(uint64_t bytes, uint64_t limit) const {
  // Not their sum, which may be too large for its type.
  return running_.bytes <= limit && bytes <= limit - running_.bytes;
}

bool ComputeLine::HasRoomFor(const Entry &entry) const {
  if (running_.tasks == 0) return true;
  const ComputeLimit &limit = limits_.at(static_cast<size_t>(entry.urgency));
  return running_.tasks < limit.tasks && HasMemoryFor(entry.bytes, limit.bytes);
}

ComputeLine::Entry *absl_nullable ComputeLine::Start() {
  for (List &list : waiting_) {
    Entry *next = list.First();
    if (next == nullptr) continue;
    if (!HasRoomFor(*next)) return nullptr;
    list.Remove(*next);
    ++running_.tasks;
    running_.bytes += next->bytes;
    return next;
  }
  return nullptr;
}

void ComputeLine::Finish(uint64_t bytes) {
  --running_.tasks;
  running_.bytes -= bytes;
}

}  // namespace bedrock
