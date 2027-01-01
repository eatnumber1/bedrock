// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/shared_state/testonly/service.h"

#include "absl/base/thread_annotations.h"
#include "tools/shared_state/testonly/counter.h"

namespace bedrock {

// Clang cannot know that taken_ is the turn.
void Turn::Take() ABSL_NO_THREAD_SAFETY_ANALYSIS {
  while (taken_.exchange(true)) taken_.wait(true);
}

void Turn::Give() ABSL_NO_THREAD_SAFETY_ANALYSIS {
  taken_ = false;
  taken_.notify_one();
}

void Service::Configure(int step) { step_ = step; }

int Service::Answer() {
  turn_.Take();
  ++answers_;
  turn_.Give();
  last_ = step_ * Count();
  return last_;
}

int Serve(Service &service, int requests) {
  int answer = 0;
  for (int i = 0; i < requests; ++i) answer = service.Answer();
  return answer;
}

}  // namespace bedrock
