// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_UNFORKED_MEMORY_H_
#define BEDROCK_UNFORKED_MEMORY_H_

#include <cstddef>
#include <span>

#include "absl/base/attributes.h"
#include "absl/status/statusor.h"

namespace bedrock {

// Pages of its own that a fork leaves out: a child has nothing mapped there.
//
// For what the kernel writes to while other threads run, in a program that may
// fork. A fork makes ordinary memory copy-on-write, and some of the kernel's
// writers hold a page without pinning it (fs/fuse/dev.c:fuse_copy_fill, Linux
// v6.18 and v7.3). If this process then writes to anything on that page, it
// goes on with a copy, and the rest of what the kernel writes is lost to it. A
// read(2) of a file or a socket copies through the page tables, and needs none
// of this.
class UnforkedMemory {
 public:
  // No memory.
  UnforkedMemory() = default;
  // `size` bytes of zeros, more than none. They take up memory once they are
  // written to, so there may be more of them than the machine has, unless it
  // counts all that is mapped (vm.overcommit_memory is 2).
  static absl::StatusOr<UnforkedMemory> OfSize(size_t size);

  UnforkedMemory(UnforkedMemory &&other) noexcept;
  UnforkedMemory &operator=(UnforkedMemory &&other) noexcept;
  UnforkedMemory(const UnforkedMemory &) = delete;
  UnforkedMemory &operator=(const UnforkedMemory &) = delete;
  ~UnforkedMemory();

  std::span<char> bytes() { return bytes_; }
  std::span<const char> bytes() const { return bytes_; }

 private:
  explicit UnforkedMemory(std::span<char> bytes ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : bytes_(bytes) {}

  // Empty when there is no memory.
  std::span<char> bytes_;
};

}  // namespace bedrock

#endif  // BEDROCK_UNFORKED_MEMORY_H_
