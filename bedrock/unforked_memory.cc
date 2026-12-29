// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/unforked_memory.h"

#include <sys/mman.h>

#include <cstddef>
#include <span>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"

namespace bedrock {

absl::StatusOr<UnforkedMemory> UnforkedMemory::OfSize(size_t size) {
  ASSIGN_OR_RETURN(void *absl_nonnull mapped,
                   syscalls::mmap(nullptr, size, PROT_READ | PROT_WRITE,
                                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE,
                                  FileDescriptor(), 0));
  // Unmaps it if the next call fails.
  UnforkedMemory memory(SpanOf(static_cast<char *>(mapped), size));
  RETURN_IF_ERROR(syscalls::madvise(memory.bytes_, MADV_DONTFORK));
  return memory;
}

UnforkedMemory::UnforkedMemory(UnforkedMemory &&other) noexcept
    : bytes_(std::exchange(other.bytes_, {})) {}

UnforkedMemory &UnforkedMemory::operator=(UnforkedMemory &&other) noexcept {
  // `other` unmaps what this had.
  std::swap(bytes_, other.bytes_);
  return *this;
}

UnforkedMemory::~UnforkedMemory() {
  if (bytes_.empty()) return;
  LogIfFailed(syscalls::munmap(bytes_.data(), bytes_.size()),
              "memory that a fork leaves out");
}

}  // namespace bedrock
