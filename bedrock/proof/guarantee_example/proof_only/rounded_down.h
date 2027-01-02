// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_ROUNDED_DOWN_H_
#define BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_ROUNDED_DOWN_H_

#include "bedrock/guarantee.h"

namespace bedrock {

// Right, but the guarantee of Halved does not say that it rounds down.
int RoundedDown(int value);

template <>
struct Guarantee<&RoundedDown> {
  static bool Allows(int value, int answer) { return answer == value >> 1; }
};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_ROUNDED_DOWN_H_
