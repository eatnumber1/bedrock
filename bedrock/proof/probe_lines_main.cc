// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes the bitcode `--input` to `--output` with a check of each line of the
// sources whose path begins with `--files` (reached_lines.h, ProbeLines), and
// what those lines are, one a line, to `--lines`. `--as` and `--dis` are the
// paths of LLVM's programs.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/proof/crux_module.h"
#include "bedrock/proof/named_arguments.h"
#include "bedrock/proof/reached_lines.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/files.h"

namespace {

absl::Status Run(std::span<const std::string> args) {
  ASSIGN_OR_RETURN(
      bedrock::NamedArguments arguments,
      bedrock::ParseNamedArguments(
          args, {"as", "dis", "ends", "files", "input", "lines", "output"}));
  ASSIGN_OR_RETURN(std::string text,
                   bedrock::OutputOf({arguments.Get("dis"),
                                      arguments.Get("input"), "-o", "-"}));
  ASSIGN_OR_RETURN(bedrock::ProbedModule probed,
                   bedrock::ProbeLines(text, arguments.Get("files"),
                                       std::vector<std::string>(absl::StrSplit(
                                           arguments.Get("ends"), ','))));
  std::string written = absl::StrCat(arguments.Get("output"), ".ll");
  RETURN_IF_ERROR(bedrock::WriteStringToFile(written, probed.text));
  RETURN_IF_ERROR(bedrock::OutputOf({arguments.Get("as"), written, "-o",
                                     arguments.Get("output")})
                      .status());
  return bedrock::WriteStringToFile(arguments.Get("lines"),
                                    absl::StrJoin(probed.lines, "\n"));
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
