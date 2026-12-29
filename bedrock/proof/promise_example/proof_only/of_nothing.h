// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_PROMISE_EXAMPLE_PROOF_ONLY_OF_NOTHING_H_
#define BEDROCK_PROOF_PROMISE_EXAMPLE_PROOF_ONLY_OF_NOTHING_H_

#include "bedrock/promise.h"

namespace bedrock {

// `value`.
int Same(int value);

// Wrong, and the proof does not see it: no call of Impossible comes back.
int OfNothing(int value);

template <>
struct Promise<&Same> {
  static bool Allows(int value, int answer) { return answer == value; }
};

template <>
struct Promise<&OfNothing> {
  static bool Allows(int value, int answer) { return answer != value; }
};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_PROMISE_EXAMPLE_PROOF_ONLY_OF_NOTHING_H_
