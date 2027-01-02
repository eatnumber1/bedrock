// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What Abseil says of how it writes a number, as a Guarantee: here, since no
// library of ours has the function. StrCat and StatusBuilder write each
// unsigned number of 64 bits with it.
#ifndef BEDROCK_ABSEIL_PROOF_PROOF_ONLY_FAST_INT_TO_BUFFER_H_
#define BEDROCK_ABSEIL_PROOF_PROOF_ONLY_FAST_INT_TO_BUFFER_H_

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "absl/base/nullability.h"
#include "absl/strings/numbers.h"
#include "bedrock/guarantee.h"
#include "bedrock/proof/guaranteed.h"
#include "bedrock/proof/proved_test.h"

namespace bedrock {

// The one of the overloads that is for uint64_t.
inline constexpr char *absl_nonnull (*absl_nonnull kFastIntToBuffer)(
    uint64_t, char *absl_nonnull) = &absl::numbers_internal::FastIntToBuffer;

// Which digits it writes is not said.
template <>
struct Guarantee<kFastIntToBuffer> {
  // That the buffer can be in memory: none goes past the end of the addresses.
  static bool Requires(uint64_t /*number*/, const char *absl_nonnull buffer) {
    return AddressOf(buffer) != 0 && AddressOf(buffer) <= UINTPTR_MAX - kSize;
  }
  static std::array<Bytes, 1> Changes(uint64_t /*number*/,
                                      char *absl_nonnull buffer) {
    return {{{.first = buffer, .size = kSize}}};
  }
  // `end` is behind the last digit, of which there is one at least.
  static bool Allows(uint64_t /*number*/, const char *absl_nonnull buffer,
                     const char *absl_nonnull end) {
    size_t digits = AddressOf(end) - AddressOf(buffer);
    return digits >= 1 && digits <= kMostDigits;
  }

 private:
  static constexpr size_t kSize = absl::numbers_internal::kFastToBufferSize;
  // `digits10` are those that can each be any digit.
  static constexpr size_t kMostDigits =
      std::numeric_limits<uint64_t>::digits10 + 1;

  static uintptr_t AddressOf(const char *absl_nonnull place) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): a number.
    return reinterpret_cast<uintptr_t>(place);
  }
};

template <>
struct AnyOf<char *> {
  static char *absl_nullable Make(const void *absl_nonnull name) {
    return std::bit_cast<char *>(Any64(name));
  }
  static bool CanMake(const char *absl_nullable /*place*/) { return true; }
  static bool IsSet(const char *absl_nullable place) {
    return IsSetNumber(place);
  }
};

}  // namespace bedrock

#endif  // BEDROCK_ABSEIL_PROOF_PROOF_ONLY_FAST_INT_TO_BUFFER_H_
