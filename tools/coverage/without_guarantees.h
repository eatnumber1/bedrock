// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_COVERAGE_WITHOUT_GUARANTEES_H_
#define BEDROCK_TOOLS_COVERAGE_WITHOUT_GUARANTEES_H_

#include <span>
#include <string>
#include <string_view>

#include "absl/status/statusor.h"

namespace bedrock {

// `lcov`, the combined report of `bazel coverage`, without the lines and the
// branches of the functions that `functions` have as `guarantee lines`, and
// without the totals of a file that has such lines. No test has to run them: a
// proof reads them, and nothing else. `functions` are the lists of the lint
// (tools/style/library_functions.md). An error if one has a line of another
// form, or if the lint refused something in it.
absl::StatusOr<std::string> WithoutGuarantees(
    std::string_view lcov, std::span<const std::string> functions);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_COVERAGE_WITHOUT_GUARANTEES_H_
