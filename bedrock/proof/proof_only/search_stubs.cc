// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The functions of the C library that search and compare bytes, as C says them:
// crux has none of its own.
#include <cstddef>

#include "absl/base/nullability.h"
#include "bedrock/span_of.h"

namespace bedrock {

// NOLINTBEGIN(misc-use-internal-linkage): the linker resolves the names.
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

int Compare(const void *absl_nonnull a, const void *absl_nonnull b,
            size_t n) __asm__("memcmp");
int Compare(const void *absl_nonnull a, const void *absl_nonnull b, size_t n) {
  auto of_a = SpanOf(static_cast<const unsigned char *absl_nonnull>(a), n);
  auto of_b = SpanOf(static_cast<const unsigned char *absl_nonnull>(b), n);
  for (size_t i = 0; i < n; ++i) {
    if (of_a[i] != of_b[i]) return of_a[i] < of_b[i] ? -1 : 1;
  }
  return 0;
}

int Differ(const void *absl_nonnull a, const void *absl_nonnull b,
           size_t n) __asm__("bcmp");
int Differ(const void *absl_nonnull a, const void *absl_nonnull b, size_t n) {
  return Compare(a, b, n);
}
// NOLINTEND(misc-use-internal-linkage)

}  // namespace bedrock
