// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/guarantee_example/proof_only/of_nothing.h"

#include "bedrock/proof/guarantee_example/proof_only/impossible.h"

namespace bedrock {

int Same(int value) { return value; }

int OfNothing(int value) { return Impossible(value); }

}  // namespace bedrock
