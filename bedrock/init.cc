// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/init.h"

// The SIG* names: include-cleaner looks for them in <signal.h>, not
// <csignal>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the names' header.
#include <signal.h>

#include <cstddef>
#include <span>

#include "absl/base/nullability.h"
#include "absl/debugging/failure_signal_handler.h"
#include "absl/debugging/symbolize.h"
#include "absl/log/initialize.h"
#include "absl/status/statusor.h"
#include "bedrock/span_of.h"
#include "bedrock/stack_unwinder.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"

namespace bedrock {
namespace {

// With a handler of its own.
constexpr bool kSanitizerWritesTraces = __has_feature(address_sanitizer) ||
                                        __has_feature(memory_sanitizer) ||
                                        __has_feature(thread_sanitizer);

// Abseil takes SIGTERM for a failure, but it is how a program is asked to end.
// At the start of main() its action is the default one or, if who started the
// program wants that, to ignore it: execve(2) leaves no handler.
//
// maybe_unused: Init drops the call in a build with such a sanitizer.
[[maybe_unused]] void InstallFailureHandler() {
  absl::StatusOr<syscalls::SignalHandler> on_termination =
      syscalls::sigaction_handler(SIGTERM);
  absl::InstallFailureSignalHandler({});
  LogIfFailed(on_termination, "SIGTERM writes a stack trace");
  if (on_termination.ok()) {
    LogIfFailed(syscalls::sigaction(SIGTERM, *on_termination),
                "SIGTERM writes a stack trace");
  }
}

}  // namespace

std::span<char *absl_nonnull> Init(int argc,
                                   char *absl_nonnull *absl_nonnull argv) {
  absl::InitializeLog();
  absl::InitializeSymbolizer("/proc/self/exe");
  UnwindStacksByTables();
  if constexpr (!kSanitizerWritesTraces) InstallFailureHandler();
  return SpanOf(argv, static_cast<size_t>(argc));
}

}  // namespace bedrock
