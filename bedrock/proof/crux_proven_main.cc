// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes what runs of crux-llvm have proven (crux_proven.bzl), a line for each:
//   crux_proven_main OUT [PROVES OVER MODE CRUX_OUTPUT N CANARIES]...
// is `PROVES over OVER`. CANARIES are N times `CHECK CRUX_OUTPUT`: runs that
// have to find CHECK, as they show that the checks of the proof are reached and
// can fail. A run that is no proof by verdict.h is an error, and so is one
// without canaries or with one that finds nothing. Then nothing is written: a
// list that is only shorter would be read as if nobody had tried.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/proof/verdict.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"

namespace {

// source: the line above that says how to call it.
constexpr size_t kOfARun = 5;
constexpr size_t kOfACanary = 2;

// The CANARIES of the run that `rest` begins with.
absl::StatusOr<std::span<const std::string>> CanariesOf(
    std::span<const std::string> rest) {
  size_t canaries = 0;
  if (rest.size() < kOfARun || !absl::SimpleAtoi(rest[kOfARun - 1], &canaries) ||
      canaries > (rest.size() - kOfARun) / kOfACanary) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "OUT [PROVES OVER MODE CRUX_OUTPUT N CANARIES]...";
  }
  return rest.subspan(kOfARun, canaries * kOfACanary);
}

absl::Status Run(std::span<const std::string> arguments) {
  if (arguments.empty()) {
    return bedrock::InvalidArgumentErrorBuilder() << "no OUT";
  }
  std::string lines;
  std::span<const std::string> rest = arguments.subspan(1);
  while (!rest.empty()) {
    ASSIGN_OR_RETURN(std::span<const std::string> canaries, CanariesOf(rest));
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
    if (canaries.empty()) {
      return bedrock::FailedPreconditionErrorBuilder()
             << rest[0] << " is not proven: it has no canaries";
    }
    size_t of_this_run = kOfARun + canaries.size();
    for (; !canaries.empty(); canaries = canaries.subspan(kOfACanary)) {
      ASSIGN_OR_RETURN(text, bedrock::ReadFileToString(canaries[1]));
      verdict = bedrock::Judge("found", text, canaries[0]);
      if (!verdict.green) {
        return bedrock::FailedPreconditionErrorBuilder()
               << rest[0] << " is not proven: no run finds \"" << canaries[0]
               << "\": " << verdict.report;
      }
    }
    absl::StrAppend(&lines, rest[0], " over ", rest[1], "\n");
    rest = rest.subspan(of_this_run);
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
