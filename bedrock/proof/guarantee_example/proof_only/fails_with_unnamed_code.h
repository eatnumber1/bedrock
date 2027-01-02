// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_FAILS_WITH_UNNAMED_CODE_H_
#define BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_FAILS_WITH_UNNAMED_CODE_H_

#include "absl/status/statusor.h"
#include "bedrock/guarantee.h"

namespace bedrock {

// An error whose code absl::StatusCode has no name for. It keeps its guarantee,
// but no stand-in answers so: a caller's proof would be of no answer at all.
inline constexpr int kUnnamedCode = 20;
absl::StatusOr<int> FailsWithUnnamedCode(int value);

template <>
struct Guarantee<&FailsWithUnnamedCode> {
  static bool Allows(int /*value*/, const absl::StatusOr<int> &answer) {
    return answer.status().raw_code() == kUnnamedCode;
  }
};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_FAILS_WITH_UNNAMED_CODE_H_
