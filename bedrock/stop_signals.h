// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_STOP_SIGNALS_H_
#define BEDROCK_STOP_SIGNALS_H_

#include "absl/status/statusor.h"
#include "bedrock/fd.h"

namespace bedrock {

// A descriptor that can be read once SIGINT or SIGTERM came. This thread and
// those that it starts don't get them otherwise.
absl::StatusOr<FileDescriptor> ReceiveStopSignals();

}  // namespace bedrock

#endif  // BEDROCK_STOP_SIGNALS_H_
