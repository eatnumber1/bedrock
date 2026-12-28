// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A program that links what no_timers.txt allows and waits for no time: the
// system calls' object, BlockingPool, and Abseil's mutex with the clock below
// it.
#include <cstdlib>

#include "absl/synchronization/mutex.h"
#include "bedrock/syscalls.h"

int main() {
  absl::Mutex mutex;
  absl::MutexLock lock(mutex);
  return bedrock::syscalls::getppid() > 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
