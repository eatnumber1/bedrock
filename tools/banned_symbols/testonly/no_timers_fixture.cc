// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A program that links what no_timers.txt allows and waits for no time: the
// system calls' object, BlockingPool, bedrock::Init, and Abseil's mutex with
// the clock below it.
#include <cstdlib>
#include <span>

#include "absl/base/nullability.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/init.h"
#include "bedrock/syscalls.h"

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> arguments = bedrock::Init(argc, argv);
  absl::Mutex mutex;
  absl::MutexLock lock(mutex);
  return bedrock::syscalls::getppid() > 0 || arguments.empty() ? EXIT_SUCCESS
                                                               : EXIT_FAILURE;
}
