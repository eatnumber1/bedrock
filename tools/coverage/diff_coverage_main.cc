// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// diff_coverage --base=REV --lcov=REPORT --prefix=DIRECTORY/...: fails if the
// commits of REV..HEAD add or change a line or a branch that no test runs
// (diff_coverage.h). The README has the other options. A path is one of the
// workspace, or absolute.
//
// It writes nothing, so the tree it checks can be read-only. It exits with 1
// for a line that is uncovered, and with 2 if there is no verdict.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "bedrock/span_of.h"
#include "tools/coverage/diff_coverage_command.h"

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> words =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  return bedrock::DiffCoverageCommand(
      std::vector<std::string>(words.begin(), words.end()));
}
