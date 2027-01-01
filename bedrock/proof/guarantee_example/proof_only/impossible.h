// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_IMPOSSIBLE_H_
#define BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_IMPOSSIBLE_H_

#include "bedrock/guarantee.h"

namespace bedrock {

// It gives `value` back, and its guarantee is to give nothing.
int Impossible(int value);

template <>
struct Guarantee<&Impossible> {
  static bool Allows(int /*value*/, int /*answer*/) { return false; }
};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_IMPOSSIBLE_H_
