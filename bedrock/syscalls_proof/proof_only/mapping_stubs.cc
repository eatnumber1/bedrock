// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The C library's calls that bedrock/unforked_memory.cc makes, through the
// wrappers of bedrock/syscalls.cc, for crux-llvm: each checks that what it was
// given is what belongs there, answers in any of the ways that it may (without
// failures if the test asks for none), and keeps what the proofs look at
// (mappings.h). errno is any number after a call that did not fail, as POSIX
// has it.
#include <sys/mman.h>
#include <sys/types.h>

#include <bit>
#include <cstddef>
#include <cstdint>

#include "absl/base/nullability.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/syscalls_proof/mappings.h"

namespace bedrock {
namespace {

constexpr uint32_t kMaxErrno = 4095;  // include/linux/err.h (Linux v6.18)

int g_errno __asm__("proof_errno");

// Where the mapping `place` is: a number, as MAP_FAILED is, which crux does not
// compare with a pointer to an object. Nothing reads or writes there.
void *absl_nonnull AddressOf(size_t place) {
  // chosen: any size keeps the two apart, and neither at null.
  constexpr uintptr_t kPageSize = 4096;
  return std::bit_cast<void *>((place + 1) * kPageSize);
}

// Whether this call is one that fails.
bool MayFail() { return g_mappings.calls_fail && Either("fails"); }
// With any errno.
int Fails() {
  uint32_t error = Any32UpTo("errno", kMaxErrno);
  CrucibleAssume(static_cast<uint8_t>(error != 0), __FILE__, __LINE__);
  g_errno = static_cast<int>(error);
  return g_errno;
}
int Succeeds() {
  g_errno = static_cast<int>(Any32("errno of a success"));
  return 0;
}

// The one that is all of what a call names.
Mapping &Mapped(const void *absl_nullable address, size_t size) {
  Mapping &mapping =
      g_mappings.all[address == g_mappings.all[1].address ? 1 : 0];
  Check(mapping.mapped && mapping.address == address && mapping.size == size,
        "the whole of what is mapped");
  return mapping;
}

}  // namespace

// NOLINTBEGIN(misc-use-internal-linkage): the linker resolves these names, as
// the C library's (the `__asm__` of each).
int *absl_nonnull ErrnoLocation() __asm__("__errno_location");
int *absl_nonnull ErrnoLocation() { return &g_errno; }

void *absl_nonnull LibcMmap(void *absl_nullable address, size_t count,
                            int protection, int flags, int fd,
                            off_t offset) __asm__("mmap64");
void *absl_nonnull LibcMmap(void *absl_nullable address, size_t count,
                            int protection, int flags, int fd, off_t offset) {
  // What MAP_NORESERVE allows is the kernel's (unforked_memory_test.cc).
  Check(address == nullptr && protection == (PROT_READ | PROT_WRITE) &&
            (flags & ~MAP_NORESERVE) == (MAP_PRIVATE | MAP_ANONYMOUS) &&
            fd == -1 && offset == 0,
        "memory of its own, wherever there is room");
  size_t place = g_mappings.made;
  Check(place < kMostMappings, "no more mappings than expected");
  if (MayFail()) {
    g_mappings.failure = Fails();
    return MAP_FAILED;
  }
  ++g_mappings.made;
  void *made = AddressOf(place);
  g_mappings.all[place] = {.address = made, .size = count, .mapped = true};
  g_mappings.failure = Succeeds();
  return made;
}

int LibcMadvise(void *absl_nullable address, size_t count,
                int advice) __asm__("madvise");
int LibcMadvise(void *absl_nullable address, size_t count, int advice) {
  Mapping &mapping = Mapped(address, count);
  Check(advice == MADV_DONTFORK, "a fork is to leave it out");
  if (MayFail()) {
    g_mappings.failure = Fails();
    return -1;
  }
  mapping.unforked = true;
  return Succeeds();
}

int LibcMunmap(void *absl_nullable address, size_t count) __asm__("munmap");
int LibcMunmap(void *absl_nullable address, size_t count) {
  Mapped(address, count).mapped = false;
  if (!MayFail()) return Succeeds();
  Fails();
  return -1;
}
// NOLINTEND(misc-use-internal-linkage)

}  // namespace bedrock
