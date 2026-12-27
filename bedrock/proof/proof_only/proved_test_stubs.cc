// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What proved_test.h declares, in the proof's build: a value is any that crux
// can give, and a check is one of crux.
#include <cstdint>

#include "absl/base/nullability.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/proof/proved_test.h"

namespace bedrock {

void Check(bool condition, const void *absl_nonnull what) {
  CrucibleAssert(static_cast<uint8_t>(condition), what, 0);
}
bool Either(const void *absl_nonnull name) {
  return (CrucibleInt8(name) & 1) != 0;
}
uint32_t Any32(const void *absl_nonnull name) {
  return static_cast<uint32_t>(CrucibleInt64(name));
}
uint32_t Any32UpTo(const void *absl_nonnull name, uint32_t most) {
  uint32_t value = Any32(name);
  CrucibleAssume(static_cast<uint8_t>(value <= most), __FILE__, 0);
  return value;
}
uint64_t Any64(const void *absl_nonnull name) {
  return static_cast<uint64_t>(CrucibleInt64(name));
}

}  // namespace bedrock
