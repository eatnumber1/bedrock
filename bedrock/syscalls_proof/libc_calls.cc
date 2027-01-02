// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/syscalls_proof/libc_calls.h"

#include <cstdint>

#include "absl/base/nullability.h"

namespace bedrock {

LibcCalls g_libc;
const void *absl_nullable g_path_of = nullptr;

void KeepCall(const LibcCall &call, int64_t answer, int error) {
  ++g_libc.calls;
  g_libc.last = call;
  g_libc.answer = answer;
  g_libc.error = error;
}

void KeepClose(int fd, int error) {
  ++g_libc.closes;
  g_libc.closed_before = g_libc.closed;
  g_libc.closed = fd;
  if (error != 0) g_libc.close_error = error;
}

}  // namespace bedrock
