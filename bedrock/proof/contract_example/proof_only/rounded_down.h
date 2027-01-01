// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_CONTRACT_EXAMPLE_PROOF_ONLY_ROUNDED_DOWN_H_
#define BEDROCK_PROOF_CONTRACT_EXAMPLE_PROOF_ONLY_ROUNDED_DOWN_H_

#include "bedrock/contract.h"

namespace bedrock {

// Right, but the contract of Halved does not say that it rounds down.
int RoundedDown(int value);

template <>
struct Contract<&RoundedDown> {
  static bool Allows(int value, int answer) { return answer == value >> 1; }
};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_CONTRACT_EXAMPLE_PROOF_ONLY_ROUNDED_DOWN_H_
