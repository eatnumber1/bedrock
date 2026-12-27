// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// For gtest's build, which has to link and runs no PROOF. A proof has
// proof_only/bytes_stubs.cc.
#include "bedrock/syscalls_proof/any_bytes.h"

#include <algorithm>
#include <span>

namespace bedrock {

void FillWithAnyBytes(std::span<char> bytes) { std::ranges::fill(bytes, '\0'); }

}  // namespace bedrock
