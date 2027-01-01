// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_GUARANTEE_CODE_H_
#define BEDROCK_PROOF_GUARANTEE_CODE_H_

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"

namespace bedrock {

// The functions F of each `struct Guarantee<&F> {` in `source`, as it names
// them. An error for a specialization in another form: its guarantee would be
// proved by nothing.
absl::StatusOr<std::vector<std::string>> GuaranteedIn(std::string_view source);

// A source that proves the guarantees of `functions`, from `headers` by the
// names that an #include has, or with BEDROCK_STAND_INS defined has the
// stand-in of each (guaranteed.h). With VACUITY a check fails if all can be
// kept.
std::string GuaranteeCode(std::span<const std::string> headers,
                          std::span<const std::string> functions);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_GUARANTEE_CODE_H_
