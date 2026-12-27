// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/proof_only/defined_step.h"

#include <cstdint>

#ifndef DEFINED_STEP
#error "the library's local_defines did not reach its source"
#endif

namespace bedrock {

uint32_t NextOf(uint32_t value) { return value + DEFINED_STEP; }

}  // namespace bedrock
