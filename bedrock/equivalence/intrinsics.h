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

// Whether only LLVM's own code runs for a call of `name`, which does no more
// with an address than machine.h knows. Any other is as a function outside:
// where a coroutine waits, others run, and `llvm.va_start` writes a list.
inline bool RunsLlvmAlone(std::string_view name) {
  constexpr auto kNames = std::to_array<std::string_view>({
      // Of an address.
      "llvm.assume",
      "llvm.expect.",
      "llvm.frameaddress",
      "llvm.is.constant.",
      "llvm.lifetime.",
      "llvm.memcpy.",
      "llvm.memmove.",
      "llvm.memset.",
      "llvm.objectsize.",
      "llvm.prefetch.",
      "llvm.read_register.",
      "llvm.returnaddress",
      "llvm.threadlocal.address.",
      // Of numbers.
      "llvm.abs.",
      "llvm.bitreverse.",
      "llvm.bswap.",
      "llvm.ceil.",
      "llvm.copysign.",
      "llvm.ctlz.",
      "llvm.ctpop.",
      "llvm.cttz.",
      "llvm.fabs.",
      "llvm.floor.",
      "llvm.fmuladd.",
      "llvm.frexp.",
      "llvm.fshl.",
      "llvm.fshr.",
      "llvm.is.fpclass.",
      "llvm.modf.",
      "llvm.rint.",
      "llvm.round.",
      "llvm.sadd.",
      "llvm.smax.",
      "llvm.smin.",
      "llvm.smul.",
      "llvm.ssub.",
      "llvm.trunc.",
      "llvm.uadd.",
      "llvm.umax.",
      "llvm.umin.",
      "llvm.umul.",
      "llvm.usub.",
      "llvm.vector.reduce.",
  });
  return absl::c_any_of(
      kNames, [&](std::string_view each) { return name.starts_with(each); });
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

// Whether a call of `name` leaves all of the memory as it is.
inline bool ChangesNoMemory(std::string_view name) {
  return RunsLlvmAlone(name) && !IsCopy(name) && !IsFill(name);
}

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_INTRINSICS_H_
