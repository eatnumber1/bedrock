// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// bedrock/status.h's errno in a status, for crux-llvm: it lies in the status's
// code, above Abseil's own codes. The real one keeps it in a payload beside a
// text, both of which crux would have to follow. So a proof over these may ask
// a status for ok() and for its errno, and not for its code or its text.
#include <cstdint>
#include <source_location>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

constexpr int kErrnoBase = 1000;

}  // namespace

absl::Status ErrnoToStatus(int error_number, std::string_view) {
  // As the real one: no error is OK (absl::ErrnoToStatusCode).
  if (error_number == 0) return absl::OkStatus();
  return {static_cast<absl::StatusCode>(kErrnoBase + error_number), ""};
}

absl::StatusOr<int> GetErrnoFromStatus(const absl::Status &status) {
  if (status.ok()) return 0;
  if (status.raw_code() <= kErrnoBase) return NotFoundErrorBuilder();
  return status.raw_code() - kErrnoBase;
}

// The real one has an errno for each of Abseil's codes too, which this has not:
// a proof that asks for one is red.
int StatusToErrno(const absl::Status &status) {
  if (status.ok()) return 0;
  CrucibleAssert(static_cast<uint8_t>(status.raw_code() > kErrnoBase),
                 "a status with an errno", 0);
  return status.raw_code() - kErrnoBase;
}

// A status keeps no message.
// NOLINTBEGIN(misc-use-internal-linkage): the linker resolves the name, as the
// symbol it overrides.
uintptr_t
NoMessage(uintptr_t inlined, std::string_view, std::source_location) __asm__(
    "_ZN4absl12lts_202608176Status21MakeRepFromStringViewEmNSt3__"
    "117basic_string_viewIcNS2_11char_traitsIcEEEENS2_15source_locationE");
uintptr_t NoMessage(uintptr_t inlined, std::string_view, std::source_location) {
  return inlined;
}
// NOLINTEND(misc-use-internal-linkage)

}  // namespace bedrock
