// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What is known of each bit of a number that was calculated from an old one,
// such as what `flags |= 4` leaves of the flags.
#ifndef BEDROCK_EQUIVALENCE_KNOWN_BITS_H_
#define BEDROCK_EQUIVALENCE_KNOWN_BITS_H_

#include <cstdint>

#include "bedrock/equivalence/term.h"

namespace bedrock {

// Of a number of up to 64 bits. A bit that is in none of them may be any.
struct KnownBits {
  uint64_t zeros = 0;  // which are 0
  uint64_t ones = 0;
  uint64_t kept = 0;  // which are those of the old number in the same place
};

// Of a & b, of a | b and of a ^ b.
KnownBits BitsOfAnd(const KnownBits &a, const KnownBits &b);
KnownBits BitsOfOr(const KnownBits &a, const KnownBits &b);
KnownBits BitsOfXor(const KnownBits &a, const KnownBits &b);
// Of a number that is one of the two.
KnownBits BitsOfEither(const KnownBits &a, const KnownBits &b);
// Of a << by and of a >> by, which is less than 64. `kept` moves with the
// others, so it is of the old number shifted by as many.
KnownBits BitsShiftedUp(const KnownBits &a, int by);
KnownBits BitsShiftedDown(const KnownBits &a, int by);

// Of `number`, if the old one is `old`.
KnownBits KnownBitsOf(TermRef number, TermRef old);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_KNOWN_BITS_H_
