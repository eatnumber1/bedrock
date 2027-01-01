// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_PLACE_OF_H_
#define BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_PLACE_OF_H_

#include "bedrock/guarantee.h"

namespace bedrock {

// Whether BytesOf gives the place of a text that has the bytes of `value`.
bool IsItsPlace(int value);

// Wrong: it does.
template <>
struct Guarantee<&IsItsPlace> {
  static bool Allows(int /*value*/, bool answer) { return !answer; }
};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_PLACE_OF_H_
