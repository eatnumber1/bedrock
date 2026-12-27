// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/syscalls_proof/libc_calls.h"

#include "absl/base/nullability.h"

namespace bedrock {

LibcCalls g_libc;
const void *absl_nullable g_path_of = nullptr;

}  // namespace bedrock
