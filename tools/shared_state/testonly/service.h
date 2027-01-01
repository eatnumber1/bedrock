// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_SHARED_STATE_TESTONLY_SERVICE_H_
#define BEDROCK_TOOLS_SHARED_STATE_TESTONLY_SERVICE_H_

#include <atomic>

#include "absl/base/attributes.h"
#include "absl/base/thread_annotations.h"

namespace bedrock {

// A lock of the project's own, as the test is told.
class ABSL_LOCKABLE Turn {
 public:
  void Take() ABSL_EXCLUSIVE_LOCK_FUNCTION();
  void Give() ABSL_UNLOCK_FUNCTION();
  // For `!turn_` in an annotation (bedrock/not_held.h).
  const Turn &operator!() const ABSL_ATTRIBUTE_LIFETIME_BOUND { return *this; }

 private:
  std::atomic<bool> taken_ = false;
};

// What the requests share: a field that is written at the start alone, one that
// each request writes, and one that each writes in its turn.
class Service {
 public:
  void Configure(int step);
  int Answer() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!turn_);

 private:
  int step_ = 1;
  int last_ = 0;
  Turn turn_;
  int answers_ ABSL_GUARDED_BY(turn_) = 0;
};

// Answers as often as `requests` says, and returns the last answer.
int Serve(Service &service, int requests);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_SHARED_STATE_TESTONLY_SERVICE_H_
