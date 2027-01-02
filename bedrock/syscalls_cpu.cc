// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/syscalls_cpu.h"

#include <sched.h>

namespace bedrock::syscalls {

int sched_getcpu() { return ::sched_getcpu(); }

}  // namespace bedrock::syscalls
