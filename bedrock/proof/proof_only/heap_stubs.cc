// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The heap for crux-llvm, which has malloc and free of its own and no operator
// new: a coroutine's frame and what a container holds come from there. As the
// real one, it never gives null: a program that is out of memory ends.
// What crux does not find: memory that is never freed, and a free() of what new
// gave or the reverse.
#include <cstddef>

#include "absl/base/nullability.h"

namespace bedrock {

void *absl_nonnull Malloc(size_t size) __asm__("malloc");
void Free(void *absl_nullable memory) __asm__("free");

}  // namespace bedrock

void *absl_nonnull operator new(size_t size) { return bedrock::Malloc(size); }
void operator delete(void *absl_nullable memory) noexcept {
  bedrock::Free(memory);
}
void operator delete(void *absl_nullable memory, size_t) noexcept {
  bedrock::Free(memory);
}
