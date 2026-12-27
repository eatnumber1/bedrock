// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Any bytes (any_bytes.h), and how they are searched.
#include <cstddef>
#include <span>

#include "absl/base/nullability.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/span_of.h"
#include "bedrock/syscalls_proof/any_bytes.h"

namespace bedrock {

void FillWithAnyBytes(std::span<char> bytes) {
  CrucibleHavocMemory(bytes.data(), bytes.size());
}

// memchr as C says it: the first byte that is `c`. The one of
// //bedrock/proof:stubs, over which this is linked, may answer with any such
// byte, or that there is none.
// NOLINTBEGIN(misc-use-internal-linkage): the linker resolves the name.
void *absl_nullable FirstByte(const void *absl_nonnull s, int c,
                              size_t n) __asm__("memchr");
void *absl_nullable FirstByte(const void *absl_nonnull s, int c, size_t n) {
  for (const unsigned char &byte :
       SpanOf(static_cast<const unsigned char *absl_nonnull>(s), n)) {
    if (byte == static_cast<unsigned char>(c)) {
      return const_cast<unsigned char *>(&byte);
    }
  }
  return nullptr;
}
// NOLINTEND(misc-use-internal-linkage)

}  // namespace bedrock
