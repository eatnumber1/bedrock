// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What some of LLVM's own functions do with an address, by their names.
#ifndef BEDROCK_EQUIVALENCE_INTRINSICS_H_
#define BEDROCK_EQUIVALENCE_INTRINSICS_H_

#include <array>
#include <string_view>

#include "absl/algorithm/container.h"

namespace bedrock {

// What LLVM says to itself, or asks, of an address.
inline bool KeepsNothing(std::string_view intrinsic) {
  constexpr auto kNames = std::to_array<std::string_view>(
      {"llvm.lifetime.", "llvm.memset.", "llvm.assume", "llvm.prefetch.",
       "llvm.invariant.", "llvm.is.constant.", "llvm.va_", "llvm.objectsize."});
  return absl::c_any_of(kNames, [&](std::string_view name) {
    return intrinsic.starts_with(name);
  });
}

// Whether only LLVM's own code runs for a call of `name`. Where a coroutine
// waits or goes on, any other function may run.
inline bool RunsLlvmAlone(std::string_view name) {
  return name.starts_with("llvm.") && !name.starts_with("llvm.coro.");
}

// Whether it copies memory, from its second operand to its first.
inline bool IsCopy(std::string_view intrinsic) {
  return intrinsic.starts_with("llvm.memcpy.") ||
         intrinsic.starts_with("llvm.memmove.");
}

// Whether it fills memory with a byte, its second operand: also those of C and
// of Linux.
inline bool IsFill(std::string_view name) {
  return name.starts_with("llvm.memset.") || name == "memset" ||
         name == "__memset";
}

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_INTRINSICS_H_
