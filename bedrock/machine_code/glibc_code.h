// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_MACHINE_CODE_GLIBC_CODE_H_
#define BEDROCK_MACHINE_CODE_GLIBC_CODE_H_

#include <cstdint>
#include <span>

#include "bedrock/machine_code/x86_64.h"

namespace bedrock {

// What some functions of one build of glibc run. Places are offsets from
// where the C library is loaded.
struct GlibcCode {
  std::span<const Code> code;
  uint64_t setjmp;   // `_setjmp`, which is what <setjmp.h> makes of setjmp.
  uint64_t longjmp;  // `longjmp`.
  // Those of <ucontext.h>.
  uint64_t getcontext = 0;
  uint64_t makecontext = 0;
  uint64_t setcontext = 0;
  // The word that has the address of __pointer_chk_guard, which glibc has had
  // since 2.44. 0 if the guard is in the thread's memory.
  uint64_t guard_address = 0;
};

// The build that is linked: a glibc_code (glibc.bzl) defines it.
const GlibcCode &LinkedGlibc();

}  // namespace bedrock

#endif  // BEDROCK_MACHINE_CODE_GLIBC_CODE_H_
