// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// A proof of code that has mistakes planted in it, each behind a switch
// (tools/own_mistakes/switched_mistakes.h). In bitcode a switch is a call of
// PlantedInProof_ with the mistake's number.
#ifndef BEDROCK_PROOF_PLANTED_PROOF_H_
#define BEDROCK_PROOF_PLANTED_PROOF_H_

#include <string>
#include <string_view>

#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/statusor.h"

namespace bedrock {

// The numbers of the mistakes that `module` (llvm-dis) has a switch of: what a
// proof of it cannot reach is not among them.
absl::btree_set<int> MistakesIn(std::string_view module);

// The text of `module` with that one mistake on.
std::string WithMistakeOn(std::string_view module, int number);

// The mistake that is on in the run of a test whose environment this is, or 0:
// TEST_RUN_NUMBER, or if there is a list PLANTED_NUMBERS, such as `,12,57,`,
// the one at that place of it.
absl::StatusOr<int> MistakeOfRun(
    const absl::flat_hash_map<std::string, std::string> &environment);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_PLANTED_PROOF_H_
