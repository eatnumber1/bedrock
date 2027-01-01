// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/rule_parallel.h"

#include <atomic>
#include <cstddef>
#include <utility>
#include <vector>

#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "bedrock/thread.h"

namespace groundrules {

absl::Status InParallel(size_t count, int threads,
                        absl::FunctionRef<void(size_t)> work) {
  std::atomic<size_t> next = 0;
  auto drain = [&] {
    for (size_t i = next++; i < count; i = next++) work(i);
  };
  // Destroying a thread waits for it: these go before what they use.
  std::vector<bedrock::Thread> workers;
  for (size_t i = 1; std::cmp_less(i, threads) && i < count; ++i) {
    ASSIGN_OR_RETURN(
        bedrock::Thread worker,
        bedrock::Thread::Start({.name = "rule logic"}, [&drain] { drain(); }));
    workers.push_back(std::move(worker));
  }
  drain();
  return absl::OkStatus();
}

}  // namespace groundrules
