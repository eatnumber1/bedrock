// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_PROMISE_EXAMPLE_PROOF_ONLY_NEARER_H_
#define BEDROCK_PROOF_PROMISE_EXAMPLE_PROOF_ONLY_NEARER_H_

#include "bedrock/promise.h"

namespace bedrock {

// `value`, or a value nearer to 0. Halved promises enough for that.
int Nearer(int value);

// The same, with no promise.
int Unproved(int value);

template <>
struct Promise<&Nearer> {
  static bool Allows(int value, int answer) {
    return value < 0 ? value <= answer && answer <= 0
                     : 0 <= answer && answer <= value;
  }
};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_PROMISE_EXAMPLE_PROOF_ONLY_NEARER_H_
