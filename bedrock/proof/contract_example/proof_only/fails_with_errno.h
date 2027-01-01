// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_CONTRACT_EXAMPLE_PROOF_ONLY_FAILS_WITH_ERRNO_H_
#define BEDROCK_PROOF_CONTRACT_EXAMPLE_PROOF_ONLY_FAILS_WITH_ERRNO_H_

#include "absl/status/statusor.h"
#include "bedrock/contract.h"

namespace bedrock {

// An error, with an errno. It keeps its contract, but no stand-in answers so.
absl::StatusOr<int> FailsWithErrno(int value);

template <>
struct Contract<&FailsWithErrno> {
  static bool Allows(int /*value*/, const absl::StatusOr<int> &answer) {
    return !answer.ok();
  }
};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_CONTRACT_EXAMPLE_PROOF_ONLY_FAILS_WITH_ERRNO_H_
