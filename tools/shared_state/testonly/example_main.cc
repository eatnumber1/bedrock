// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Serves three requests.
#include "tools/shared_state/testonly/service.h"

int main() {
  // chosen: two that no default and no count of one gives.
  constexpr int kStep = 2;
  constexpr int kRequests = 3;
  bedrock::Service service;
  service.Configure(kStep);
  return bedrock::Serve(service, kRequests) == kStep * kRequests ? 0 : 1;
}
