// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/shared_state/testonly/service.h"

#include "tools/shared_state/testonly/counter.h"

namespace bedrock {

void Service::Configure(int step) { step_ = step; }

int Service::Answer() {
  last_ = step_ * Count();
  return last_;
}

int Serve(Service &service, int requests) {
  int answer = 0;
  for (int i = 0; i < requests; ++i) answer = service.Answer();
  return answer;
}

}  // namespace bedrock
