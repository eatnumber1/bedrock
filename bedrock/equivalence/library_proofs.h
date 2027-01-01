// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What is proven of each function of a library.
#ifndef BEDROCK_EQUIVALENCE_LIBRARY_PROOFS_H_
#define BEDROCK_EQUIVALENCE_LIBRARY_PROOFS_H_

#include <span>
#include <string>
#include <string_view>

#include "absl/status/statusor.h"

namespace bedrock {

// The report (equivalence_main) of the property_test `target`.
struct ClaimReport {
  std::string target;
  std::string report;
};

// What is proven of each function of `functions`, the LIBRARY_functions.txt of
// the lint (tools/style/library_functions.md). `guarantees` are the reports of
// ProvenIn and ProvenByCrux (guarantees.h). What `claims` prove of a function
// is said too, but proves nothing of all that it may be given. README.md says
// what the lines mean.
//
// The guarantees must be this library's own alone: a private function of
// another library may have the symbol of one here.
absl::StatusOr<std::string> LibraryProofs(
    std::string_view functions, std::span<const std::string> guarantees,
    std::span<const ClaimReport> claims);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_LIBRARY_PROOFS_H_
