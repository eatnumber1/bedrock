// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_SINK_ADDRESSES_TESTONLY_OPTIMIZE_H_
#define BEDROCK_TOOLS_SINK_ADDRESSES_TESTONLY_OPTIMIZE_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"

namespace bedrock {

struct Optimized {
  // Of wait(2).
  int wait_status = 0;
  // LLVM's text of the program.
  std::string text;
  // What clang says.
  std::string errors;
};

// Optimizes `text`, a program in LLVM's language, with the test's --clang and
// its --plugin, at -O1 if `options` say nothing else.
absl::StatusOr<Optimized> Optimize(
    std::string_view text, const std::vector<std::string> &options = {});

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_SINK_ADDRESSES_TESTONLY_OPTIMIZE_H_
