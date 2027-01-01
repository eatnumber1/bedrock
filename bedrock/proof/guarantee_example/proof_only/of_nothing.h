// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_OF_NOTHING_H_
#define BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_OF_NOTHING_H_

#include "bedrock/guarantee.h"

namespace bedrock {

// `value`.
int Same(int value);

// Wrong, and the proof does not see it: no call of Impossible comes back.
int OfNothing(int value);

template <>
struct Guarantee<&Same> {
  static bool Allows(int value, int answer) { return answer == value; }
};

template <>
struct Guarantee<&OfNothing> {
  static bool Allows(int value, int answer) { return answer != value; }
};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_OF_NOTHING_H_
