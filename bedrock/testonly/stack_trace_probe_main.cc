// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Writes the stack trace of a call in it, one address in a line, as
// stack_unwinder_stripped_test.cc wants it.
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "absl/base/attributes.h"
#include "absl/debugging/stacktrace.h"
#include "absl/strings/str_format.h"
#include "bedrock/stack_unwinder.h"

namespace {

constexpr size_t kMostFrames = 50;

ABSL_ATTRIBUTE_NOINLINE ABSL_ATTRIBUTE_NO_TAIL_CALL void WriteTrace() {
  std::array<void *, kMostFrames> pcs = {};
  int depth = absl::GetStackTrace(pcs.data(), static_cast<int>(pcs.size()),
                                  /*skip_count=*/0);
  for (const void *pc : std::span(pcs).first(static_cast<size_t>(depth))) {
    absl::PrintF("%d\n", reinterpret_cast<uintptr_t>(pc));
  }
}

ABSL_ATTRIBUTE_NOINLINE ABSL_ATTRIBUTE_NO_TAIL_CALL void CallWriteTrace() {
  WriteTrace();
}

}  // namespace

int main() {
  bedrock::UnwindStacksByTables();
  CallWriteTrace();
}
