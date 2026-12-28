// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_COVERAGE_REACHED_BY_PROOFS_H_
#define BEDROCK_TOOLS_COVERAGE_REACHED_BY_PROOFS_H_

#include <cstddef>
#include <string>
#include <string_view>

#include "absl/functional/function_ref.h"
#include "absl/status/statusor.h"

namespace bedrock {

struct CoverageWithProofs {
  std::string lcov;
  size_t lines_added = 0;
  // With them the share of the branches that are taken can rise, though no test
  // or proof takes one more.
  size_t branches_left_out = 0;
};

// `lcov`, the combined report of `bazel coverage`, with each line that no test
// ran and a proof runs as run once. `reached` are the proofs' reports
// (bedrock/proof/crux.bzl, reached_lines), one after another; `source_of` gives
// the text of a file. A line that only closes what is open (`}`, `});`) has no
// code that a proof could name: it counts if the line right above it does. The
// branches of a line that is added are left out, since the proofs do not say
// which way each went. A count that a test made stays. An error if a line of
// `reached` has another form, `lcov` ends within the record of a file, or
// `source_of` fails.
absl::StatusOr<CoverageWithProofs> AddReachedLines(
    std::string_view lcov, std::string_view reached,
    absl::FunctionRef<absl::StatusOr<std::string>(std::string_view path)>
        source_of);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_COVERAGE_REACHED_BY_PROOFS_H_
