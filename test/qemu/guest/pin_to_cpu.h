// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Pins the calling thread to one CPU, for the guests that write markers
// from each CPU in turn.
#ifndef TEST_QEMU_GUEST_PIN_TO_CPU_H_
#define TEST_QEMU_GUEST_PIN_TO_CPU_H_

#include "absl/status/status.h"
#include "bedrock/cpu_set.h"
#include "bedrock/syscalls_process.h"

namespace dcfs {

// sched_setaffinity(2) of the calling thread to the one `cpu`. EINVAL for a
// `cpu` that the machine lacks or a mask cannot hold.
inline absl::Status PinToCpu(int cpu) {
  return syscalls::sched_setaffinity(0, bedrock::CpuSetOf(cpu));
}

}  // namespace dcfs

#endif  // TEST_QEMU_GUEST_PIN_TO_CPU_H_
