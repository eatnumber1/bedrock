// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/guarantee_example/proof_only/fails_with_errno.h"

#include <cerrno>

#include "absl/status/statusor.h"
#include "bedrock/status.h"

namespace bedrock {

absl::StatusOr<int> FailsWithErrno(int /*value*/) {
  return ErrnoToStatus(EIO, "to read");
}

}  // namespace bedrock
