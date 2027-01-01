// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What crux-llvm has proven of parts of a program, as its text says it.
//
// The text has a line for each, a comment to LLVM:
//   ; by crux: assembly test_bit over cpu x86_64
// program_text (equivalence.bzl) takes them only from a crux_proven, which is
// not built unless each proof holds (//bedrock/proof:crux_proven.bzl).
#ifndef BEDROCK_EQUIVALENCE_CRUX_PROOFS_H_
#define BEDROCK_EQUIVALENCE_CRUX_PROOFS_H_

#include <string>
#include <string_view>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"

namespace bedrock {

// What the proofs take for granted themselves, by what they prove.
using CruxProofs = absl::btree_map<std::string, absl::btree_set<std::string>>;

// The lines for a program's text, and what they say there.
std::string CruxProofLines(const CruxProofs &proofs);
CruxProofs CruxProofsIn(std::string_view program);

// Those of a file of crux_proven, which has no `; by crux: `.
CruxProofs CruxProofsOf(std::string_view file);

// What is taken for granted where `what` is used: itself, if it is not proven.
absl::btree_set<std::string> RestsOn(const CruxProofs &proofs,
                                     std::string_view what);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_CRUX_PROOFS_H_
