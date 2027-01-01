// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/guarantee_example/proof_only/rounded_down.h"

#include "bedrock/proof/guarantee_example/proof_only/halved.h"

namespace bedrock {

int RoundedDown(int value) { return Halved(value); }

}  // namespace bedrock
