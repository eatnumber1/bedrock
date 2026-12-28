// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// bedrock/status.h's errno in a status, for crux-llvm: it lies in the status's
// raw code, above Abseil's own codes. The real one keeps it in a payload beside
// a text, both of which crux would have to follow. Over these (`errnos` in
// proved_test.bzl) a status answers as the real one for ok(), its codes, its
// errno and whether dcfs produced it (errno_stubs_test.cc), and a proof that
// asks an error for its text, a payload or a source location, or whether it
// equals one of the same code, is red (harness_errno_refusals.cc).
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/functional/function_ref.h"
// What this file defines, Abseil declares there.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wprivate-header"
#include "absl/status/internal/status_internal.h"
#pragma clang diagnostic pop
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/cord.h"
#include "absl/types/source_location.h"
#include "absl/types/span.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

// Where the errnos of the kernel's answers begin, and those that dcfs chose.
constexpr int kForwarded = 10000;
constexpr int kProduced = 20000;
constexpr int kMaxErrno = 4095;  // include/linux/err.h:MAX_ERRNO (Linux v6.18)

absl::Status OfErrno(int base, int error_number) {
  // As the real one: no error is OK (absl::ErrnoToStatusCode).
  if (error_number == 0) return absl::OkStatus();
  CrucibleAssert(
      static_cast<uint8_t>(error_number > 0 && error_number <= kMaxErrno),
      "an errno in a status", 0);
  return {static_cast<absl::StatusCode>(base + error_number), ""};
}

// The code that the constructor of `status` was given, as the real raw_code()
// reads it: above two bits, the lower of them set, or behind a pointer
// (absl/status/status.h, rep_; 20260817).
int Stored(const absl::Status &status) {
  static_assert(sizeof(status) == sizeof(uintptr_t));
  uintptr_t rep = *reinterpret_cast<const uintptr_t *>(&status);
  if ((rep & 1) != 0) return static_cast<int>(rep >> 2);
  using Rep = absl::status_internal::StatusRep;
  // NOLINTNEXTLINE(performance-no-int-to-ptr): Abseil keeps it as an integer.
  return static_cast<int>(reinterpret_cast<const Rep *>(rep)->code());
}

// The errno in a status, or 0.
int ErrnoIn(const absl::Status &status) {
  int stored = Stored(status);
  if (stored > kProduced) return stored - kProduced;
  return stored > kForwarded ? stored - kForwarded : 0;
}

void Refuse(const absl::Status &status, const void *absl_nonnull what) {
  CrucibleAssert(static_cast<uint8_t>(status.ok()), what, 0);
}

}  // namespace

absl::Status ErrnoToStatus(int error_number, std::string_view) {
  return OfErrno(kForwarded, error_number);
}

absl::Status ProducedErrnoToStatus(int error_number, std::string_view) {
  return OfErrno(kProduced, error_number);
}

absl::StatusOr<int> GetErrnoFromStatus(const absl::Status &status) {
  int error = ErrnoIn(status);
  if (!status.ok() && error == 0) return NotFoundErrorBuilder();
  return error;
}

bool ProducedByDcfs(const absl::Status &status) {
  constexpr auto kOwn = std::to_array({EMFILE, ENFILE, ENOMEM, EBADF, EFAULT});
  if (status.ok()) return false;
  int error = ErrnoIn(status);
  return error == 0 || Stored(status) > kProduced ||
         std::ranges::any_of(kOwn, [&](int own) { return own == error; });
}

absl::Status MarkProducedByDcfs(absl::Status status) {
  int error = ErrnoIn(status);
  // One without an errno is dcfs's already.
  return error == 0 ? std::move(status) : OfErrno(kProduced, error);
}

// The linker resolves the names, as the symbols they override, and each returns
// the type that its symbol returns.
// NOLINTBEGIN(misc-use-internal-linkage,modernize-use-string-view)

// For an errno what absl::ErrnoToStatus, which the real ErrnoToStatus calls,
// gives it.
int RawCode(const absl::Status *absl_nonnull status) __asm__(
    "_ZNK4absl12lts_202608176Status8raw_codeEv");
int RawCode(const absl::Status *absl_nonnull status) {
  int error = ErrnoIn(*status);
  return error == 0 ? Stored(*status)
                    : static_cast<int>(absl::ErrnoToStatusCode(error));
}

std::string_view Text(const absl::Status *absl_nonnull status) __asm__(
    "_ZNK4absl12lts_202608176Status7messageEv");
std::string_view Text(const absl::Status *absl_nonnull status) {
  Refuse(*status, "no text of an error");
  return {};
}

std::string TextOf(uintptr_t rep, absl::StatusToStringMode mode) __asm__(
    "_ZN4absl12lts_202608176Status12ToStringSlowEmNS0_18StatusToStringModeE");
std::string TextOf(uintptr_t, absl::StatusToStringMode) {
  // Only an error comes here.
  CrucibleAssert(0, "no text of an error", 0);
  return {};
}

std::optional<absl::Cord>
Payload(const absl::Status *absl_nonnull status, std::string_view type_url) __asm__(
    "_ZNK4absl12lts_202608176Status10GetPayloadENSt3__"
    "117basic_string_viewIcNS2_11char_"
    "traitsIcEEEE");
std::optional<absl::Cord> Payload(const absl::Status *absl_nonnull status,
                                  std::string_view) {
  Refuse(*status, "no payload of an error");
  return std::nullopt;
}

bool Erased(const absl::Status *absl_nonnull status, std::string_view type_url) __asm__(
    "_ZN4absl12lts_202608176Status12ErasePayloadENSt3__"
    "117basic_string_viewIcNS2_11char_traitsIcEEEE");
bool Erased(const absl::Status *absl_nonnull status, std::string_view) {
  Refuse(*status, "no payload of an error");
  return false;
}

using Visitor = absl::FunctionRef<void(std::string_view, const absl::Cord &)>;
void EachPayload(const absl::Status *absl_nonnull status, Visitor visitor) __asm__(
    "_ZNK4absl12lts_202608176Status14ForEachPayloadENS0_11FunctionRefIFvNSt3__"
    "117basic_string_viewIcNS3_11char_traitsIcEEEERKNS0_4CordEEEE");
void EachPayload(const absl::Status *absl_nonnull status, Visitor) {
  Refuse(*status, "no payload of an error");
}

absl::Span<const absl::SourceLocation>
Locations(const absl::Status *absl_nonnull status) __asm__(
    "_ZNK4absl12lts_202608176Status18GetSourceLocationsEv");
absl::Span<const absl::SourceLocation> Locations(
    const absl::Status *absl_nonnull status) {
  Refuse(*status, "no source location of an error");
  return {};
}

bool Equal(const absl::Status &a, const absl::Status &b) __asm__(
    "_ZN4absl12lts_20260817eqERKNS0_6StatusES3_");
bool Equal(const absl::Status &a, const absl::Status &b) {
  if (a.ok() || b.ok()) return a.ok() == b.ok();
  if (a.raw_code() != b.raw_code()) return false;
  Refuse(a, "no equality of two errors of one code");
  return false;
}

// A status keeps no message.
uintptr_t
NoMessage(uintptr_t inlined, std::string_view, std::source_location) __asm__(
    "_ZN4absl12lts_202608176Status21MakeRepFromStringViewEmNSt3__"
    "117basic_string_viewIcNS2_11char_traitsIcEEEENS2_15source_locationE");
uintptr_t NoMessage(uintptr_t inlined, std::string_view, std::source_location) {
  return inlined;
}
// NOLINTEND(misc-use-internal-linkage,modernize-use-string-view)

}  // namespace bedrock
