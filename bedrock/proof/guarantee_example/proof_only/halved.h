// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_HALVED_H_
#define BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_HALVED_H_

#include <cstdint>

#include "bedrock/guarantee.h"

namespace bedrock {

// Half of `value`, rounded down.
int Halved(int value);

// It does not say which way an odd one is rounded.
template <>
struct Guarantee<&Halved> {
  static bool Allows(int value, int answer) {
    int64_t off = int64_t{value} - (2 * int64_t{answer});
    return -1 <= off && off <= 1;
  }
};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_HALVED_H_
