// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes to OUT whether the two programs do the same (check.h):
//   equivalence_main Z3 BEFORE.ll NOW.ll SPEC OUT
// It fails only if it cannot tell: that they differ is an answer.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"

namespace {

// chosen: the CPUs of a small machine. What waits is the solver.
constexpr size_t kThreads = 4;

absl::Status Run(std::span<const std::string> arguments) {
  // source: the line below that says how to call it.
  constexpr size_t kOut = 4;
  // source: the same line.
  constexpr size_t kCount = 5;
  if (arguments.size() != kCount) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "Z3 BEFORE.ll NOW.ll SPEC OUT";
  }
  ASSIGN_OR_RETURN(std::string before_text,
                   bedrock::ReadFileToString(arguments[1]));
  ASSIGN_OR_RETURN(std::string now_text,
                   bedrock::ReadFileToString(arguments[2]));
  ASSIGN_OR_RETURN(std::string spec_text,
                   bedrock::ReadFileToString(arguments[3]));
  ASSIGN_OR_RETURN(bedrock::Spec spec, bedrock::ParseSpec(spec_text));
  std::vector<std::string> roots = bedrock::RootsOf(spec);
  ASSIGN_OR_RETURN(bedrock::Module before,
                   bedrock::ParseModule(before_text, roots));
  ASSIGN_OR_RETURN(bedrock::Module now, bedrock::ParseModule(now_text, roots));
  bedrock::Solver solver(arguments[0]);
  ASSIGN_OR_RETURN(
      bedrock::Report report,
      bedrock::Compare(before, now, spec, solver, {.threads = kThreads}));
  std::string out = report.same() ? "same\n" : "not proven\n";
  for (const auto &function : report.functions) {
    absl::StrAppend(&out, function.failures.empty() ? "same " : "not proven ",
                    function.name, ": ", function.places, " places, ",
                    function.paths, " paths\n");
    for (const std::string &failure : function.failures) {
      absl::StrAppend(&out, "  ", failure, "\n");
    }
  }
  for (const std::string &difference : report.differences) {
    absl::StrAppend(&out, "may differ: ", difference, "\n");
  }
  for (const std::string &assumption : report.assumptions) {
    absl::StrAppend(&out, "assumed: ", assumption, "\n");
  }
  absl::StrAppend(&out, solver.questions(), " questions\n");
  return bedrock::WriteStringToFile(arguments[kOut], out);
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::vector<std::string> arguments(given.begin(), given.end());
  absl::Status status = Run(arguments);
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "equivalence: %s\n", status.ToString());
  return 1;
}
