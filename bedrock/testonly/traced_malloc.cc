// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// malloc, mmap and the like, which also say in valgrind's log what they give
// and take (shared_trace.h). Without valgrind they are as ever.
#include <sys/mman.h>
#include <sys/types.h>

#include <bit>
#include <cstddef>
#include <cstdint>

#include "absl/base/nullability.h"
#include "bedrock/testonly/shared_trace.h"
#include "valgrind.h"

// The target's linkopts bring every call of malloc and the like here. mmap64 is
// mmap for a file that is compiled for large files, as SQLite is.
// NOLINTBEGIN(bugprone-reserved-identifier,readability-identifier-naming)
extern "C" {
void *absl_nullable __real_malloc(size_t size);
void *absl_nullable __real_calloc(size_t count, size_t size);
void *absl_nullable __real_realloc(void *absl_nullable block, size_t size);
void *absl_nullable __real_aligned_alloc(size_t alignment, size_t size);
int __real_posix_memalign(void *absl_nullable *absl_nonnull block,
                          size_t alignment, size_t size);
void __real_free(void *absl_nullable block);
void *absl_nullable __real_mmap(void *absl_nullable address, size_t size,
                                int protection, int flags, int fd,
                                off_t offset);
int __real_munmap(void *absl_nonnull address, size_t size);

decltype(__real_malloc) __wrap_malloc;
decltype(__real_calloc) __wrap_calloc;
decltype(__real_realloc) __wrap_realloc;
decltype(__real_aligned_alloc) __wrap_aligned_alloc;
decltype(__real_posix_memalign) __wrap_posix_memalign;
decltype(__real_free) __wrap_free;
decltype(__real_mmap) __wrap_mmap;
decltype(__real_mmap) __wrap_mmap64;
decltype(__real_munmap) __wrap_munmap;
}

namespace bedrock {
namespace {

// valgrind.h has functions that say of themselves that they are not used, and
// that format as printf(3) does. The names are literals, so a NUL ends them.
// NOLINTBEGIN(cppcoreguidelines-pro-type-vararg,cppcoreguidelines-pro-type-cstyle-cast,bugprone-suspicious-stringview-data-usage)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-format-attr-call"
#pragma clang diagnostic ignored "-Wused-but-marked-unused"
void *absl_nullable Given(void *absl_nullable block, size_t size) {
  if (block != nullptr) {
    VALGRIND_PRINTF_BACKTRACE("%s %lx %lx\n", kBlockGiven.data(),
                              std::bit_cast<uintptr_t>(block), size);
  }
  return block;
}

void Taken(void *absl_nullable block) {
  if (block == nullptr) return;
  VALGRIND_PRINTF("%s %lx\n", kBlockTaken.data(),
                  std::bit_cast<uintptr_t>(block));
}
#pragma clang diagnostic pop
// NOLINTEND(cppcoreguidelines-pro-type-vararg,cppcoreguidelines-pro-type-cstyle-cast,bugprone-suspicious-stringview-data-usage)

}  // namespace
}  // namespace bedrock

extern "C" {
void *absl_nullable __wrap_malloc(size_t size) {
  return bedrock::Given(__real_malloc(size), size);
}
void *absl_nullable __wrap_calloc(size_t count, size_t size) {
  return bedrock::Given(__real_calloc(count, size), count * size);
}
void *absl_nullable __wrap_realloc(void *absl_nullable block, size_t size) {
  bedrock::Taken(block);
  return bedrock::Given(__real_realloc(block, size), size);
}
void *absl_nullable __wrap_aligned_alloc(size_t alignment, size_t size) {
  return bedrock::Given(__real_aligned_alloc(alignment, size), size);
}
int __wrap_posix_memalign(void *absl_nullable *absl_nonnull block,
                          size_t alignment, size_t size) {
  int error = __real_posix_memalign(block, alignment, size);
  if (error == 0) bedrock::Given(*block, size);
  return error;
}
void __wrap_free(void *absl_nullable block) {
  bedrock::Taken(block);
  __real_free(block);
}
void *absl_nullable __wrap_mmap(void *absl_nullable address, size_t size,
                                int protection, int flags, int fd,
                                off_t offset) {
  void *mapped = __real_mmap(address, size, protection, flags, fd, offset);
  return mapped == MAP_FAILED ? mapped : bedrock::Given(mapped, size);
}
void *absl_nullable __wrap_mmap64(void *absl_nullable address, size_t size,
                                  int protection, int flags, int fd,
                                  off_t offset) {
  return __wrap_mmap(address, size, protection, flags, fd, offset);
}
int __wrap_munmap(void *absl_nonnull address, size_t size) {
  bedrock::Taken(address);
  return __real_munmap(address, size);
}
}
// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)
