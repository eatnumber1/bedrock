// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_CONTRACT_EXAMPLE_PROOF_ONLY_IMPOSSIBLE_H_
#define BEDROCK_PROOF_CONTRACT_EXAMPLE_PROOF_ONLY_IMPOSSIBLE_H_

#include "bedrock/contract.h"

namespace bedrock {

// It gives `value` back, and its contract is to give nothing.
int Impossible(int value);

template <>
struct Contract<&Impossible> {
  static bool Allows(int /*value*/, int /*answer*/) { return false; }
};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_CONTRACT_EXAMPLE_PROOF_ONLY_IMPOSSIBLE_H_
