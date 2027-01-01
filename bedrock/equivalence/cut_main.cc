// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes what a proof comes to (cut.h):
//   cut_main PROGRAM.ll SPEC OUT.ll OUT.txt [CLAIM]
// With `--over_guarantees` first, guarantees_main wrote SPEC.
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/equivalence/cut.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"

namespace {

absl::Status Run(std::span<const std::string> arguments) {
  auto writer = bedrock::SpecWriter::kAuthor;
  if (!arguments.empty() && arguments[0] == "--over_guarantees") {
    writer = bedrock::SpecWriter::kGuarantees;
    arguments = arguments.subspan(1);
  }
  // source: the line above that says how to call it.
  constexpr size_t kProgram = 0;
  // source: the same line.
  constexpr size_t kSpec = 1;
  // source: the same line.
  constexpr size_t kOutProgram = 2;
  // source: the same line.
  constexpr size_t kOutSpec = 3;
  // source: the same line: what follows is the claim.
  constexpr size_t kCount = 4;
  if (arguments.size() != kCount && arguments.size() != kCount + 1) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "PROGRAM.ll SPEC OUT.ll OUT.txt [CLAIM]";
  }
  ASSIGN_OR_RETURN(std::string program,
                   bedrock::ReadFileToString(arguments[kProgram]));
  ASSIGN_OR_RETURN(std::string spec,
                   bedrock::ReadFileToString(arguments[kSpec]));
  std::optional<std::string_view> claim;
  if (arguments.size() > kCount) claim = arguments[kCount];
  ASSIGN_OR_RETURN(bedrock::Cut cut,
                   bedrock::CutOf(program, spec, claim, writer));
  RETURN_IF_ERROR(
      bedrock::WriteStringToFile(arguments[kOutProgram], cut.program));
  return bedrock::WriteStringToFile(arguments[kOutSpec], cut.spec);
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::vector<std::string> arguments(given.begin(), given.end());
  absl::Status status = Run(arguments);
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "cut: %s\n", status.ToString());
  return 1;
}
