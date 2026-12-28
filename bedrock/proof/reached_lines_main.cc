// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes to `--output` which of `--lines` (probe_lines_main.cc) crux-llvm's
// output `--crux` says that the proof runs (reached_lines.h, ReachedLines).
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "bedrock/proof/named_arguments.h"
#include "bedrock/proof/reached_lines.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/files.h"

namespace {

absl::Status Run(std::span<const std::string> args) {
  ASSIGN_OR_RETURN(
      bedrock::NamedArguments arguments,
      bedrock::ParseNamedArguments(args, {"crux", "lines", "output"}));
  ASSIGN_OR_RETURN(std::string crux,
                   bedrock::ReadFileToString(arguments.Get("crux")));
  ASSIGN_OR_RETURN(std::string lines,
                   bedrock::ReadFileToString(arguments.Get("lines")));
  ASSIGN_OR_RETURN(std::string report,
                   bedrock::ReachedLines(
                       crux, absl::StrSplit(lines, '\n', absl::SkipEmpty())));
  return bedrock::WriteStringToFile(arguments.Get("output"), report);
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::Status made = Run(std::vector<std::string>(args.begin(), args.end()));
  if (!made.ok()) {
    absl::FPrintF(stderr, "%s\n", made.ToString());
    return 1;
  }
  return 0;
}
