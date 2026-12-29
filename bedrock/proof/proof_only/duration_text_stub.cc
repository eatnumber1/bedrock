// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include <string>

#include "absl/time/time.h"

namespace bedrock {

// absl::FormatDuration, for the message of an error, which no proof reads.
// The linker resolves the name, and the type is what its symbol returns.
// NOLINTBEGIN(misc-use-internal-linkage,modernize-use-string-view)
std::string FormatNothing(absl::Duration) __asm__(
    "_ZN4absl12lts_2026081714FormatDurationENS0_8DurationE");
std::string FormatNothing(absl::Duration) { return {}; }
// NOLINTEND(misc-use-internal-linkage,modernize-use-string-view)

}  // namespace bedrock
