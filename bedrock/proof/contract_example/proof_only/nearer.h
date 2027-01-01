// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_CONTRACT_EXAMPLE_PROOF_ONLY_NEARER_H_
#define BEDROCK_PROOF_CONTRACT_EXAMPLE_PROOF_ONLY_NEARER_H_

#include "bedrock/contract.h"

namespace bedrock {

// `value`, or a value nearer to 0. The contract of Halved says enough for that.
int Nearer(int value);

// The same, with no contract.
int Unproved(int value);

// `value`, and counts its calls: a caller's proof does not see that.
extern int calls_counted;
inline int Counted(int value) {
  ++calls_counted;
  return value;
}

template <>
struct Contract<&Counted> {
  static bool Allows(int value, int answer) { return answer == value; }
};

template <>
struct Contract<&Nearer> {
  static bool Allows(int value, int answer) {
    return value < 0 ? value <= answer && answer <= 0
                     : 0 <= answer && answer <= value;
  }
};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_CONTRACT_EXAMPLE_PROOF_ONLY_NEARER_H_
