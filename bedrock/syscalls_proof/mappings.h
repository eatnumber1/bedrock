// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The memory that a process maps, as the stand-ins for the C library's calls
// (mapping_stubs.cc) see it, for the proofs of bedrock/unforked_memory.cc. They
// check on the way what a call may be given at that point.
#ifndef BEDROCK_SYSCALLS_PROOF_MAPPINGS_H_
#define BEDROCK_SYSCALLS_PROOF_MAPPINGS_H_

#include <array>
#include <cstddef>

#include "absl/base/nullability.h"

namespace bedrock {

inline constexpr size_t kMostMappings = 2;

struct Mapping {
  void *absl_nullable address = nullptr;
  size_t size = 0;
  bool mapped = false;
  bool unforked = false;  // a fork leaves it out
};

struct Mappings {
  bool calls_fail = false;  // each may; the test sets it
  std::array<Mapping, kMostMappings> all = {};
  size_t made = 0;
  // The errno of the last mmap(2) or madvise(2), or 0 for one that was done.
  int failure = 0;
};

extern Mappings g_mappings;

}  // namespace bedrock

#endif  // BEDROCK_SYSCALLS_PROOF_MAPPINGS_H_
