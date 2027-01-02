// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/guarantee_example/proof_only/fails_with_unnamed_code.h"

#include "absl/status/status.h"
#include "absl/status/statusor.h"

namespace bedrock {

absl::StatusOr<int> FailsWithUnnamedCode(int /*value*/) {
  return absl::Status(static_cast<absl::StatusCode>(kUnnamedCode), "");
}

}  // namespace bedrock
