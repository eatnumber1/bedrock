// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// What the proofs of stand-ins for assembly share. It is for crux-llvm alone.
#ifndef BEDROCK_EQUIVALENCE_PROOF_ONLY_TEXT_SCENE_H_
#define BEDROCK_EQUIVALENCE_PROOF_ONLY_TEXT_SCENE_H_

#include <cstdint>
#include <span>

namespace bedrock {

// What a function with a text in assembly did.
struct Ran {
  // What it was given as a third argument, any number.
  uint64_t third = 0;
  uint64_t rax = 0;
  bool keeps_rax = false;
  // The word that the text reads or changes.
  uint64_t before = 0;
  uint64_t after = 0;
};

// Runs `code`, a function of an address and of `second`, on any machine. The
// address is `offset` bytes behind a word. There is no other memory than that
// word and the return address, so what comes to any other is red. It returns,
// and changes no register but %rax, and not the return address.
Ran RunText(std::span<const uint8_t> code, uint64_t offset, uint64_t second);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_PROOF_ONLY_TEXT_SCENE_H_
