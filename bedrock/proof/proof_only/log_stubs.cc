// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// LOG and VLOG for the proofs of functions that go on after a line: nothing is
// written. What a proof could decide by is any of the real answers: whether a
// verbose line is on, and how long a text is, whose bytes it may not read.
// (`void *` is absl's object for the message, whose header is absl's own; what
// tools/parser_proof's io_stubs.cc has of it is not repeated.)
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "bedrock/proof/crucible.h"

namespace bedrock {
namespace {

// A std::string of libc++ that has its bytes on the heap.
struct LongString {
  size_t capacity;  // the lowest bit says that it is one
  size_t size;
  void *absl_nonnull bytes;
};
static_assert(sizeof(LongString) == sizeof(std::string));

bool Either(const void *absl_nonnull name) {
  return (CrucibleInt8(name) & 1) != 0;
}

// No errno's name in glibc is longer (EPROTONOSUPPORT).
constexpr size_t kLongestName = 15;
using Name = std::array<char, kLongestName + 1>;

}  // namespace

void *absl_nonnull Malloc(size_t size) __asm__("malloc");

// The linker resolves these names, as the symbols they override (the `__asm__`
// of each), and each returns the type that its symbol returns.
// NOLINTBEGIN(misc-use-internal-linkage,modernize-use-string-view)
void LogStartInfo(void *absl_nonnull, const void *absl_nonnull, int) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessageC1EPKciNS2_7InfoTagE");
void LogStartInfo(void *absl_nonnull, const void *absl_nonnull, int) {}
void LogStartWarning(void *absl_nonnull, const void *absl_nonnull, int) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessageC1EPKciNS2_10WarningTagE");
void LogStartWarning(void *absl_nonnull, const void *absl_nonnull, int) {}

void LogText(void *absl_nonnull, std::string_view) __asm__(
    "_ZN4absl12lts_2026081712log_"
    "internal10LogMessage19CopyToEncodedBufferILNS2_"
    "10StringTypeE1EEEvNSt3__117basic_string_viewIcNS5_11char_traitsIcEEEE");
void LogText(void *absl_nonnull, std::string_view) {}

void *absl_nonnull
LogView(void *absl_nonnull message ABSL_ATTRIBUTE_LIFETIME_BOUND, std::string_view) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessagelsENSt3__"
    "117basic_string_viewIcNS3_11char_traitsIcEEEE");
void *absl_nonnull LogView(void *absl_nonnull message, std::string_view) {
  return message;
}
void *absl_nonnull
LogString(void *absl_nonnull message ABSL_ATTRIBUTE_LIFETIME_BOUND, const std::string &) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessagelsERKNSt3__"
    "112basic_stringIcNS3_11char_traitsIcEENS3_9allocatorIcEEEE");
void *absl_nonnull LogString(void *absl_nonnull message, const std::string &) {
  return message;
}
void *absl_nonnull
LogLong(void *absl_nonnull message ABSL_ATTRIBUTE_LIFETIME_BOUND, const int64_t &) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessagelsIlEERS2_RKT_");
void *absl_nonnull LogLong(void *absl_nonnull message, const int64_t &) {
  return message;
}
void *absl_nonnull
LogUnsigned(void *absl_nonnull message ABSL_ATTRIBUTE_LIFETIME_BOUND, const uint64_t &) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessagelsImEERS2_RKT_");
void *absl_nonnull LogUnsigned(void *absl_nonnull message, const uint64_t &) {
  return message;
}
void *absl_nonnull
LogVerbosity(void *absl_nonnull message ABSL_ATTRIBUTE_LIFETIME_BOUND, int) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessage13WithVerbosityEi");
void *absl_nonnull LogVerbosity(void *absl_nonnull message, int) {
  return message;
}
bool VlogIsOn(void *absl_nonnull, int) __asm__(
    "_ZN4absl12lts_2026081712log_internal8VLogSite14SlowIsEnabled1Ei");
bool VlogIsOn(void *absl_nonnull, int) { return Either("verbose"); }
bool VlogIsOnAt(void *absl_nonnull, int, int) __asm__(
    "_ZN4absl12lts_2026081712log_internal8VLogSite13SlowIsEnabledEii");
bool VlogIsOnAt(void *absl_nonnull, int, int) { return Either("verbose"); }
// A name (bedrock/escape.h), for a line: as long as it was, or up to four times
// that. Its bytes are never set, so a proof that reads one is red. (`text` is
// where the caller has the string that is returned.)
void EscapedName(void *absl_nonnull text, std::string_view) __asm__(
    "_ZN7bedrock11EscapeBytesENSt3__117basic_string_viewIcNS0_11ch"
    "ar_traitsIcEEEE");
void EscapedName(void *absl_nonnull text, std::string_view name) {
  constexpr size_t kMostOfAByte = 4;  // "\xNN"
  auto size = static_cast<size_t>(CrucibleInt64("escaped length"));
  CrucibleAssume(static_cast<uint8_t>(size >= name.size() &&
                                      size / kMostOfAByte <= name.size()),
                 __FILE__, __LINE__);
  *static_cast<LongString *absl_nonnull>(text) = {
      .capacity = size | 1, .size = size, .bytes = Malloc(1)};
}
// An errno's name, for a line: any text that is not empty. Or none, as for a
// number that is no errno.
const void *absl_nullable ErrnoText(int) __asm__("strerrorname_np");
const void *absl_nullable ErrnoText(int error) {
  // include/uapi/asm-generic/errno.h:EHWPOISON (Linux v6.18).
  constexpr int kLast = 133;
  // No errno has it: EWOULDBLOCK is EAGAIN there
  // (include/uapi/asm-generic/errno.h:EWOULDBLOCK).
  constexpr int kNone = 41;
  // Nor this one: EDEADLOCK is EDEADLK there
  // (include/uapi/asm-generic/errno.h:EDEADLOCK).
  constexpr int kNoneEither = 58;
  if (error < 0 || error > kLast || error == kNone || error == kNoneEither) {
    return nullptr;
  }
  auto *name = static_cast<Name *absl_nonnull>(Malloc(sizeof(Name)));
  CrucibleHavocMemory(name, sizeof(Name));
  CrucibleAssume(static_cast<uint8_t>(name->front() != 0), __FILE__, __LINE__);
  name->back() = 0;
  return name;
}
// NOLINTEND(misc-use-internal-linkage,modernize-use-string-view)

}  // namespace bedrock
