// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes what runs of crux-llvm have proven (crux_proven.bzl), a line for each:
//   crux_proven_main OUT [PROVES OVER MODE CRUX_OUTPUT]...
// is `PROVES over OVER`. A run that is no proof by verdict.h is an error, and
// then nothing is written: a list that is only shorter would be read as if
// nobody had tried.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/proof/verdict.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"

namespace {

absl::Status Run(std::span<const std::string> arguments) {
  // source: the line above that says how to call it.
  constexpr size_t kOfARun = 4;
  if (arguments.size() % kOfARun != 1) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "OUT [PROVES OVER MODE CRUX_OUTPUT]...";
  }
  std::string lines;
  for (std::span<const std::string> rest = arguments.subspan(1); !rest.empty();
       rest = rest.subspan(kOfARun)) {
    const std::string &mode = rest[2];
    if (mode != "valid" && mode != "merged") {
      return bedrock::InvalidArgumentErrorBuilder()
             << rest[0] << ": " << mode << " is not the mode of a proof";
    }
    ASSIGN_OR_RETURN(std::string text, bedrock::ReadFileToString(rest[3]));
    bedrock::Verdict verdict = bedrock::Judge(mode, text, "");
    if (!verdict.green) {
      return bedrock::FailedPreconditionErrorBuilder()
             << rest[0] << " is not proven: " << verdict.report;
    }
    absl::StrAppend(&lines, rest[0], " over ", rest[1], "\n");
  }
  return bedrock::WriteStringToFile(arguments[0], lines);
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::vector<std::string> arguments(given.begin(), given.end());
  absl::Status status = Run(arguments);
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "crux_proven: %s\n", status.ToString());
  return 1;
}
