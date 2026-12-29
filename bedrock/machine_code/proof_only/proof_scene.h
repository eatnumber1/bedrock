// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// What the proofs of this directory share. It is for crux-llvm alone.
#ifndef BEDROCK_MACHINE_CODE_PROOF_ONLY_PROOF_SCENE_H_
#define BEDROCK_MACHINE_CODE_PROOF_ONLY_PROOF_SCENE_H_

#include <cstddef>
#include <cstdint>
#include <span>

#include "bedrock/machine_code/jump_scene.h"
#include "bedrock/machine_code/x86_64.h"

namespace bedrock {

void Assume(bool condition);

// Any value for each word.
void Anything(std::span<uint64_t> words);

// Anywhere, but that nothing overlaps.
Addresses AnyAddresses();

// Whether `place` is not in the C library.
bool IsOutside(const Addresses &at, uint64_t place);

// The same words from `from` on.
bool Same(std::span<const uint64_t> a, std::span<const uint64_t> b,
          size_t from = 0);

// The registers that a call gives back as they were, but for the stack pointer.
bool SameKept(const Cpu &a, const Cpu &b);

}  // namespace bedrock

#endif  // BEDROCK_MACHINE_CODE_PROOF_ONLY_PROOF_SCENE_H_
