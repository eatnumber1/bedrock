// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_SINK_ADDRESSES_SINK_ADDRESSES_H_
#define BEDROCK_TOOLS_SINK_ADDRESSES_SINK_ADDRESSES_H_

#include "llvm/Analysis/LoopInfo.h"
#include "llvm/IR/Function.h"

namespace bedrock {

// Calculates `base + constant` again where it is used, if a call lies between,
// so that it is not held in a register over the call (README.md). Returns
// whether it changed the function.
bool SinkAddresses(llvm::Function &function, const llvm::LoopInfo &loops);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_SINK_ADDRESSES_SINK_ADDRESSES_H_
