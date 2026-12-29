// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_PROMISE_CODE_H_
#define BEDROCK_PROOF_PROMISE_CODE_H_

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"

namespace bedrock {

// The functions F of each `struct Promise<&F> {` in `source`, as it names them.
// An error for a specialization in another form: its promise would be proved by
// nothing.
absl::StatusOr<std::vector<std::string>> PromisedIn(std::string_view source);

// A source that proves the promises of `functions`, from `headers` by the names
// that an #include has, or with BEDROCK_STAND_INS defined has the stand-in of
// each (promised.h). With VACUITY a check fails if all can be kept.
std::string PromiseCode(std::span<const std::string> headers,
                        std::span<const std::string> functions);

}  // namespace bedrock

#endif  // BEDROCK_PROOF_PROMISE_CODE_H_
