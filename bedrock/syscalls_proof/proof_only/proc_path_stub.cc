// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// ProcFdPath (bedrock/fd.h), for the wrappers that hand its path to a call: it
// keeps which descriptor it was asked for, and gives a text of two bytes. And
// absl::InvalidArgumentError, by which they refuse, without its text: beside
// //bedrock/proof's errno_stubs.cc, which keep a status in one number.
#include <source_location>
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "bedrock/fd.h"
#include "bedrock/syscalls_proof/libc_calls.h"

namespace bedrock {

// bedrock/fd.h declares the type that it returns.
// NOLINTNEXTLINE(modernize-use-string-view)
std::string ProcFdPath(const FileDescriptor &fd) {
  g_path_of = &fd;
  return "/N";
}

// NOLINTBEGIN(misc-use-internal-linkage): the linker resolves the name.
absl::Status InvalidWithoutText(std::string_view, std::source_location) __asm__(
    "_ZN4absl12lts_2026081715status_internal13MakeErrorImplILi3EEENS0_6StatusE"
    "NSt3__117basic_string_viewIcNS4_11char_traitsIcEEEENS4_15source_location"
    "E");
absl::Status InvalidWithoutText(std::string_view, std::source_location) {
  return {absl::StatusCode::kInvalidArgument, ""};
}
// NOLINTEND(misc-use-internal-linkage)

}  // namespace bedrock
