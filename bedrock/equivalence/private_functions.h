// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whether the proofs of its callers prove a private function that has no
// guarantee of its own.
#ifndef BEDROCK_EQUIVALENCE_PRIVATE_FUNCTIONS_H_
#define BEDROCK_EQUIVALENCE_PRIVATE_FUNCTIONS_H_

#include <span>
#include <string>
#include <string_view>

#include "absl/status/statusor.h"

namespace bedrock {

// What is so of each private function of `functions`, the LIBRARY_functions.txt
// of the lint (tools/style/library_functions.md), that has no guarantee of its
// own. `reports` are those of ProvenIn (guarantees.h). README.md says what the
// lines mean.
//
// The reports must be of this library's own guarantees alone: a private
// function of another library may have the symbol of one here.
absl::StatusOr<std::string> CarriedBy(std::string_view functions,
                                      std::span<const std::string> reports);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_PRIVATE_FUNCTIONS_H_
