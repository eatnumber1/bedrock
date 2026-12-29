// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_MACHINE_CODE_GLIBC_CODE_SOURCE_H_
#define BEDROCK_MACHINE_CODE_GLIBC_CODE_SOURCE_H_

#include <string>
#include <string_view>

#include "absl/status/statusor.h"

namespace bedrock {

// The C++ source of a GlibcCode (glibc_code.h) from `elf`, a libc.so.6: the
// instructions that a setjmp and a longjmp run. It finds them by running both
// once with the model, and a proof that comes to another instruction is red.
// An error if `elf` is no such library, or runs what the model does not have.
absl::StatusOr<std::string> GlibcCodeSource(std::string_view elf);

}  // namespace bedrock

#endif  // BEDROCK_MACHINE_CODE_GLIBC_CODE_SOURCE_H_
