// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_SYSCALLS_CPU_H_
#define BEDROCK_SYSCALLS_CPU_H_

// Apart from the other wrappers, so that what asks for its CPU, and may have a
// mutex, can reach no call that waits (PerCpu).
namespace bedrock::syscalls {

// sched_getcpu(3): the CPU that the calling thread runs on, which may be
// another by now. -1 where the kernel does not say (ENOSYS).
int sched_getcpu();

}  // namespace bedrock::syscalls

#endif  // BEDROCK_SYSCALLS_CPU_H_
