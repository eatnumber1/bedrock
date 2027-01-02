// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What Abseil says of how it writes a number, as a Guarantee: here, since no
// library of ours has the function. StrCat and StatusBuilder write each
// unsigned number of 64 bits with it.
#ifndef BEDROCK_ABSEIL_PROOF_PROOF_ONLY_FAST_INT_TO_BUFFER_H_
#define BEDROCK_ABSEIL_PROOF_PROOF_ONLY_FAST_INT_TO_BUFFER_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "absl/base/nullability.h"
#include "absl/strings/numbers.h"
#include "bedrock/equivalence/object.h"
#include "bedrock/guarantee.h"

namespace bedrock {

// The type of each overload, by which one is picked. Abseil has it so: no text
// of ours is given as a `char *`.
template <typename Number, typename Char = char>
using WritesNumber = Char *absl_nonnull(Number, Char *absl_nonnull);

// Which digits it writes is not said.
template <>
struct Guarantee<static_cast<WritesNumber<uint64_t> *>(
    &absl::numbers_internal::FastIntToBuffer)> {
  // That the buffer is there, as memory can be: it is not at 0, and does not go
  // past the end of the addresses.
  static bool Requires(uint64_t /*number*/, const void *absl_nonnull buffer) {
    // Not &&, which makes a way for each, in every walk that writes a number.
    return (static_cast<unsigned>(AddressOf(buffer) - 1 < UINTPTR_MAX - kSize) &
            static_cast<unsigned>(bedrock_has_object(buffer, kSize))) != 0;
  }
  static std::array<Bytes, 1> Changes(uint64_t /*number*/,
                                      void *absl_nonnull buffer) {
    return {{{.first = buffer, .size = kSize}}};
  }
  // `end` is behind the last digit, of which there is one at least.
  static bool Allows(uint64_t /*number*/, const void *absl_nonnull buffer,
                     const void *absl_nonnull end) {
    size_t digits = AddressOf(end) - AddressOf(buffer);
    return digits - 1 < kMostDigits;
  }

 private:
  static constexpr size_t kSize = absl::numbers_internal::kFastToBufferSize;
  // `digits10` are those that can each be any digit.
  static constexpr size_t kMostDigits =
      std::numeric_limits<uint64_t>::digits10 + 1;

  static uintptr_t AddressOf(const void *absl_nonnull place) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): a number.
    return reinterpret_cast<uintptr_t>(place);
  }
};

}  // namespace bedrock

#endif  // BEDROCK_ABSEIL_PROOF_PROOF_ONLY_FAST_INT_TO_BUFFER_H_
