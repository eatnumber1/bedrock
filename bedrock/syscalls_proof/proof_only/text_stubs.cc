// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The texts that the wrappers make of an error, for the message or the log,
// which no proof reads: beside those of //bedrock/proof:stubs and :log_stubs.
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/status/status.h"

namespace bedrock {

// The linker resolves these names (the `__asm__` of each), and each returns the
// type that its symbol returns.
// NOLINTBEGIN(misc-use-internal-linkage,modernize-use-string-view)

// The text of an error, which nothing reads.
std::string FormatNothing(std::string_view, std::span<const void *>) __asm__(
    "_ZN4absl12lts_2026081719str_format_internal10FormatPackENS1_"
    "21UntypedFormatSpecImplENS0_4SpanIKNS1_13FormatArgImplEEE");
std::string FormatNothing(std::string_view, std::span<const void *>) {
  return {};
}

// A number streamed into the text of an error, beside those of
// //bedrock/proof:stubs.
void *absl_nonnull StreamLong(void *absl_nonnull stream, int64_t) __asm__(
    "_ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEl");
void *absl_nonnull StreamLong(void *absl_nonnull stream, int64_t) {
  return stream;
}
void *absl_nonnull StreamUnsigned(void *absl_nonnull stream, uint64_t) __asm__(
    "_ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEElsEm");
void *absl_nonnull StreamUnsigned(void *absl_nonnull stream, uint64_t) {
  return stream;
}
// An error in the text of another.
void *absl_nonnull
StreamStatus(void *absl_nonnull stream, const absl::Status &) __asm__(
    "_ZN4absl12lts_20260817lsERNSt3__113basic_ostreamIcNS1_11char_traitsIcEEEER"
    "KNS0_6StatusE");
void *absl_nonnull StreamStatus(void *absl_nonnull stream,
                                const absl::Status &) {
  return stream;
}
// The end of that text's stream.
void StreamEnd(void *absl_nonnull, const void *absl_nonnull) __asm__(
    "_ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED2Ev");
void StreamEnd(void *absl_nonnull, const void *absl_nonnull) {}
void StreamBaseEnd(void *absl_nonnull) __asm__(
    "_ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev");
void StreamBaseEnd(void *absl_nonnull) {}

// The line of the log of a close that failed, beside //bedrock/proof:log_stubs.
void LogStartError(void *absl_nonnull, const void *absl_nonnull, int) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessageC1EPKciNS2_8ErrorTagE");
void LogStartError(void *absl_nonnull, const void *absl_nonnull, int) {}
void LogLiteral(void *absl_nonnull, std::string_view) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessage19CopyToEncodedBufferILNS2"
    "_10StringTypeE0EEEvNSt3__117basic_string_viewIcNS5_11char_traitsIcEEEE");
void LogLiteral(void *absl_nonnull, std::string_view) {}
void *absl_nonnull
LogStatus(void *absl_nonnull message, const absl::Status &) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessagelsINS0_6StatusEEERS2_RKT"
    "_");
void *absl_nonnull LogStatus(void *absl_nonnull message, const absl::Status &) {
  return message;
}
void *absl_nonnull LogInt(void *absl_nonnull message, const int &) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessagelsIiEERS2_RKT_");
void *absl_nonnull LogInt(void *absl_nonnull message, const int &) {
  return message;
}
void LogFlush(void *absl_nonnull) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessage5FlushEv");
void LogFlush(void *absl_nonnull) {}
void LogEnd(void *absl_nonnull) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessageD1Ev");
void LogEnd(void *absl_nonnull) {}
// NOLINTEND(misc-use-internal-linkage,modernize-use-string-view)

}  // namespace bedrock
