// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What two requests share, as text: a guest prints it on its console, and a
// test on the host, which has the program's debug information, reads it.
#ifndef BEDROCK_TESTONLY_SHARED_RECORD_H_
#define BEDROCK_TESTONLY_SHARED_RECORD_H_

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

#include "absl/status/statusor.h"
#include "bedrock/testonly/shared_trace.h"

namespace bedrock {

// The orders of a pair: the first request before the second, and after it.
inline constexpr size_t kOrders = 2;

struct SharedRecord {
  // Such as `getattr+lookup`.
  std::string pair;
  std::array<SharedBytes, kOrders> orders;
};

// Lines that each begin with `shared_memory: `, among which there may be others
// when they are read. The last has the number of them, so that a part of them
// isn't read as all.
std::string RenderSharedRecord(const SharedRecord &record);

// An error if `text` has not all the lines of one record.
absl::StatusOr<SharedRecord> ParseSharedRecord(std::string_view text);

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_SHARED_RECORD_H_
