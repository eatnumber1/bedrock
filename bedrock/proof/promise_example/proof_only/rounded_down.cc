// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/promise_example/proof_only/rounded_down.h"

#include "bedrock/proof/promise_example/proof_only/halved.h"

namespace bedrock {

int RoundedDown(int value) { return Halved(value); }

}  // namespace bedrock
