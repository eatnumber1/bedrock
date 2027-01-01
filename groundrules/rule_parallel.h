// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef GROUNDRULES_RULE_PARALLEL_H_
#define GROUNDRULES_RULE_PARALLEL_H_

#include <cstddef>

#include "absl/functional/function_ref.h"
#include "absl/status/status.h"

namespace groundrules {

// Calls `work` with each number below `count` once, on `threads` threads, the
// caller's among them, and returns when all are done. `work` must be safe to
// call from several threads. An error is of a thread that could not start:
// some numbers may then have been left out.
absl::Status InParallel(size_t count, int threads,
                        absl::FunctionRef<void(size_t)> work);

}  // namespace groundrules

#endif  // GROUNDRULES_RULE_PARALLEL_H_
