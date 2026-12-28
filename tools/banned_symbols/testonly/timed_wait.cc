// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A library with a timed wait of Abseil that is defined in a header, for the
// test that the shared list sees it.
#include "tools/banned_symbols/testonly/timed_wait.h"

#include "absl/synchronization/mutex.h"
#include "absl/time/time.h"

namespace bedrock {

bool WaitsByTheClock(absl::CondVar &changed, absl::Mutex &mutex) {
  absl::MutexLock lock(mutex);
  // The wait cannot signal: nothing runs this library.
  return changed.WaitWithTimeout(&mutex, absl::Seconds(1));
}

}  // namespace bedrock
