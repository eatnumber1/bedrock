// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The lines of a range that change no behaviour (unchanged_lines.h):
//
//   unchanged_lines --base=REV --head=REV [--namespace=NAME]
//       [--workspace=DIR]
//
// It prints the rows of FormatUnchangedRows: `file ADDED NAME` for each file
// the range changes with lines, and `unchanged LINE NAME` for each of its
// lines that change no behaviour or hold no code. NAME of --namespace is the
// project's namespace. The repository is the current directory unless DIR is
// given. It exits with 2 for wrong arguments and for a git that failed.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "bedrock/span_of.h"
#include "tools/coverage/unchanged_lines_command.h"

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> words =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  return bedrock::UnchangedLinesCommand(
      std::vector<std::string>(words.begin(), words.end()));
}
