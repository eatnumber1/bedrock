// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// A proof of code that has mistakes planted in it, each behind a switch
// (tools/redundant_tests/switched_mistakes.h). In bitcode a switch is a call of
// PlantedInProof_ with the mistake's number.
#ifndef BEDROCK_PROOF_PLANTED_PROOF_H_
#define BEDROCK_PROOF_PLANTED_PROOF_H_

#include <optional>
#include <string>
#include <string_view>

#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"

namespace bedrock {

// The numbers of the mistakes that `module` (llvm-dis) has a switch of: what a
// proof of it cannot reach is not among them.
absl::btree_set<int> MistakesIn(std::string_view module);

// The text of `module` with that one mistake on.
std::string WithMistakeOn(std::string_view module, int number);

// The mistake that is on in the run of a test, or 0: TEST_RUN_NUMBER, or if
// there is a list --planted_numbers, such as `,12,57,`, the one at that place
// of it. `run_number` is missing when Bazel has not set TEST_RUN_NUMBER.
absl::StatusOr<int> MistakeOfRun(
    std::optional<std::string_view> run_number,
    std::optional<std::string_view> planted_numbers);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_PLANTED_PROOF_H_
