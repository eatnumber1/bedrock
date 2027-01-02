// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/stop_signals.h"

#include <bits/types/sigset_t.h>
// NOLINTNEXTLINE(modernize-deprecated-headers): <csignal> lacks the calls
#include <signal.h>

#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "bedrock/fd.h"
#include "bedrock/syscalls.h"

namespace bedrock {

absl::StatusOr<FileDescriptor> ReceiveStopSignals() {
  sigset_t signals;
  sigemptyset(&signals);
  sigaddset(&signals, SIGINT);
  sigaddset(&signals, SIGTERM);
  RETURN_IF_ERROR(syscalls::pthread_sigmask(SIG_BLOCK, signals));
  return syscalls::signalfd(signals);
}

}  // namespace bedrock
