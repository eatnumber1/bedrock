// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/guarantee_example/proof_only/nearer.h"

#include "bedrock/proof/guarantee_example/proof_only/halved.h"

namespace bedrock {

int Nearer(int value) { return Halved(value); }

int Unproved(int value) { return Nearer(value); }

int calls_counted = 0;

}  // namespace bedrock
