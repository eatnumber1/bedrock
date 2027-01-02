// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The C library's calls that have a guarantee, as it says.
#include "bedrock/proof/guaranteed.h"
#include "bedrock/syscalls_proof/libc_guarantees.h"

namespace bedrock {

template struct StandInFor<&LibcClose>;
template struct StandInFor<&LibcEventfd>;
template struct StandInFor<&LibcEventfdWrite>;
template struct StandInFor<&LibcFallocate>;
template struct StandInFor<&LibcFanotifyInit>;
template struct StandInFor<&LibcFchdir>;
template struct StandInFor<&LibcFchmod>;
template struct StandInFor<&LibcFcntl>;
template struct StandInFor<&LibcFdatasync>;
template struct StandInFor<&LibcFgetxattr>;
template struct StandInFor<&LibcFlistxattr>;
template struct StandInFor<&LibcFsmount>;
template struct StandInFor<&LibcFsync>;
template struct StandInFor<&LibcFtruncate>;
template struct StandInFor<&LibcGetdents64>;
template struct StandInFor<&LibcGetxattr>;
template struct StandInFor<&LibcInotifyInit1>;
template struct StandInFor<&LibcInotifyRmWatch>;
template struct StandInFor<&LibcIoctl>;
template struct StandInFor<&LibcListxattr>;
template struct StandInFor<&LibcLseek>;
template struct StandInFor<&LibcPidfdGetfd>;
template struct StandInFor<&LibcPidfdOpen>;
template struct StandInFor<&LibcPosixFadvise>;
template struct StandInFor<&LibcPrctl>;
template struct StandInFor<&LibcPread>;
template struct StandInFor<&LibcPwrite>;
template struct StandInFor<&LibcRead>;
template struct StandInFor<&LibcReadlinkat>;
template struct StandInFor<&LibcSend>;
template struct StandInFor<&LibcSetns>;
template struct StandInFor<&LibcSetresgid>;
template struct StandInFor<&LibcSetresgidOfThread>;
template struct StandInFor<&LibcSetresuid>;
template struct StandInFor<&LibcSetresuidOfThread>;
template struct StandInFor<&LibcSetsid>;
template struct StandInFor<&LibcSyncFileRange>;
template struct StandInFor<&LibcSyncfs>;
template struct StandInFor<&LibcUnshare>;
template struct StandInFor<&LibcWrite>;

}  // namespace bedrock
