// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// bedrock/unforked_memory.cc as it is, over the wrappers of bedrock/syscalls.cc
// as they are, over the calls that map memory (mapping_stubs.cc). Proved:
// - for every size and whichever calls fail, memory that is given is all of a
//   mapping of that size that a fork leaves out, and without it the error is
//   the errno of the call that failed;
// - each mapping is unmapped once, whole: when the call after it fails, or with
//   its last owner, and not before. A move leaves nothing behind.
//
// Not covered: a size of 0; owners of other sizes than the two below, and calls
// that fail for them; what the log says of a munmap(2) that fails; and that a
// child does not have such memory, which is the kernel's
// (unforked_memory_test.cc).

#include <cstddef>
#include <span>
#include <utility>

#include "absl/status/statusor.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/status.h"
#include "bedrock/syscalls_proof/mappings.h"
#include "bedrock/unforked_memory.h"

namespace bedrock {
namespace {

// Whether `bytes` are what `mapping` maps.
bool Has(std::span<const char> bytes, const Mapping &mapping) {
  return mapping.mapped && mapping.unforked &&
         bytes.data() == mapping.address && bytes.size() == mapping.size;
}

PROOF(UnforkedMemoryProofTest, IsWholeOrAnError) {
  g_mappings = {.calls_fail = true};
  const Mapping &mapping = g_mappings.all[0];
  size_t size = Any64("size");
  if (size == 0) return;  // mmap(2) refuses it
  {
    absl::StatusOr<UnforkedMemory> memory = UnforkedMemory::OfSize(size);
    EXPECT_EQ(StatusToErrno(memory.status()), g_mappings.failure);
    if (memory.ok()) {
      EXPECT_TRUE(Has(memory->bytes(), mapping));
      EXPECT_EQ(memory->bytes().size(), size);
    } else {
      EXPECT_FALSE(mapping.mapped);
    }
    SOMETIMES(memory.ok());
    SOMETIMES(!memory.ok() && g_mappings.made == 0);
    SOMETIMES(!memory.ok() && g_mappings.made == 1);
  }
  EXPECT_FALSE(mapping.mapped);
}

PROOF(UnforkedMemoryProofTest, HasOneOwner) {
  g_mappings = {};
  const Mapping &first = g_mappings.all[0];
  const Mapping &second = g_mappings.all[1];
  {
    absl::StatusOr<UnforkedMemory> one = UnforkedMemory::OfSize(1);
    absl::StatusOr<UnforkedMemory> other = UnforkedMemory::OfSize(2);
    UnforkedMemory last;
    EXPECT_TRUE(last.bytes().empty());
    {
      UnforkedMemory moved(*std::move(one));
      // It is as one that was made without memory.
      // NOLINTNEXTLINE(bugprone-use-after-move)
      EXPECT_TRUE(one->bytes().empty());
      EXPECT_TRUE(Has(moved.bytes(), first));
      last = std::move(moved);
    }
    EXPECT_TRUE(Has(std::as_const(last).bytes(), first));
    // What it had goes with the one that it is given.
    {
      UnforkedMemory given(*std::move(other));
      last = std::move(given);
    }
    EXPECT_TRUE(Has(last.bytes(), second));
    EXPECT_FALSE(first.mapped);
    SOMETIMES(second.mapped);
  }
  EXPECT_FALSE(second.mapped);
}

}  // namespace
}  // namespace bedrock
