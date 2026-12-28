// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/work_count.h"

#include <cstdint>

#include "absl/base/nullability.h"

namespace bedrock {
namespace {

// Before main too: a constructor of a global counts.
constinit thread_local uint64_t blocks_run = 0;

}  // namespace

// NOLINTBEGIN(misc-use-internal-linkage): clang's calls are in other files.

// What clang calls in each block with -fsanitize-coverage=trace-pc-guard, and
// must not in these (https://clang.llvm.org/docs, "Tracing PCs with guards").
[[clang::no_sanitize("coverage")]] void CountBlock(
    uint32_t *absl_nullable guard) asm("__sanitizer_cov_trace_pc_guard");
void CountBlock(uint32_t *absl_nullable /*guard*/) { ++blocks_run; }

// It calls this at the start of the program, with the guards of all blocks.
[[clang::no_sanitize("coverage")]] void NoteGuards(
    uint32_t *absl_nullable start,
    uint32_t *absl_nullable stop) asm("__sanitizer_cov_trace_pc_guard_init");
void NoteGuards(uint32_t *absl_nullable /*start*/,
                uint32_t *absl_nullable /*stop*/) {}
// NOLINTEND(misc-use-internal-linkage)

uint64_t BlocksRun() { return blocks_run; }

}  // namespace bedrock
