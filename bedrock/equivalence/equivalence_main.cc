// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes to OUT whether the two programs do the same (check.h), or whether one
// has its properties (property.h), and fails only if it cannot tell:
//   equivalence_main Z3 BEFORE.ll NOW.ll SPEC OUT
//   equivalence_main Z3 PROGRAM.ll SPEC OUT
// With `--cut`, PROGRAM.ll and SPEC are a cut (cut.h), and with
// `--over_guarantees` next, guarantees_main wrote SPEC. `--only=NAME` is of the
// function NAME (its old name) alone, until something of it is not proven. With
// `--until=FAILURE` after that, each is looked at until there is a case in
// which it fails by FAILURE, a part of its text.
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/strip.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/property.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"

namespace {

// chosen: the CPUs of a small machine. What waits is the solver.
constexpr size_t kThreads = 4;

absl::StatusOr<bedrock::Report> ReportOn(std::span<const std::string> programs,
                                         std::string_view spec_text,
                                         bedrock::SpecWriter writer,
                                         const bedrock::CompareOptions &options,
                                         bedrock::Solver &solver) {
  ASSIGN_OR_RETURN(std::string first, bedrock::ReadFileToString(programs[0]));
  if (programs.size() == 1) {
    ASSIGN_OR_RETURN(bedrock::Spec spec,
                     bedrock::ParseSpec(spec_text, first, writer));
    return bedrock::Prove(first, std::move(spec), solver, options);
  }
  ASSIGN_OR_RETURN(std::string second, bedrock::ReadFileToString(programs[1]));
  ASSIGN_OR_RETURN(bedrock::Spec spec,
                   bedrock::ParseSpecOfTwo(spec_text, first, second));
  std::vector<std::string> roots = bedrock::RootsOf(spec);
  ASSIGN_OR_RETURN(bedrock::Module before, bedrock::ParseModule(first, roots));
  ASSIGN_OR_RETURN(bedrock::Module now, bedrock::ParseModule(second, roots));
  return bedrock::Compare(before, now, spec, solver, options);
}

// What `option` is given, if `arguments` begin with it. Takes it away then.
std::optional<std::string> Take(std::string_view option,
                                std::span<const std::string> &arguments) {
  if (arguments.empty()) return std::nullopt;
  std::string_view value = arguments[0];
  if (!absl::ConsumePrefix(&value, option)) return std::nullopt;
  arguments = arguments.subspan(1);
  return std::string(value);
}

// The same of the options that say how much to look at.
void TakeUntil(std::span<const std::string> &arguments,
               bedrock::CompareOptions &options) {
  options.only = Take("--only=", arguments);
  options.all_failures = !options.only.has_value();
  options.until = Take("--until=", arguments).value_or("");
}

std::string LinesOf(const bedrock::FunctionReport &function) {
  std::string lines = absl::StrCat(
      function.failures.empty() ? "same " : "not proven ", function.name, ": ",
      function.places, " places, ", function.paths, " paths\n");
  for (const std::string &failure : function.failures) {
    absl::StrAppend(&lines, "  ", failure, "\n");
  }
  if (!function.failures.empty()) return lines;
  for (const auto &[of, never] : function.never_in) {
    absl::StrAppend(&lines, "of: ", of, " by ", function.name, "\n");
  }
  return lines;
}

absl::Status Run(std::span<const std::string> arguments) {
  // source: the lines above that say how to call it.
  constexpr size_t kCount = 5;
  bedrock::CompareOptions options = {.threads = kThreads};
  options.of_a_cut = Take("--cut", arguments).has_value();
  auto writer = Take("--over_guarantees", arguments).has_value()
                    ? bedrock::SpecWriter::kGuarantees
                    : bedrock::SpecWriter::kAuthor;
  TakeUntil(arguments, options);
  if (arguments.size() != kCount && arguments.size() + 1 != kCount) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "Z3 BEFORE.ll NOW.ll SPEC OUT, or Z3 PROGRAM.ll SPEC OUT, both "
              "with --only=NAME before them or without";
  }
  std::span<const std::string> files = arguments.last(2);
  ASSIGN_OR_RETURN(std::string spec_text, bedrock::ReadFileToString(files[0]));
  bedrock::Solver solver(arguments[0]);
  ASSIGN_OR_RETURN(bedrock::Report report,
                   ReportOn(arguments.subspan(1, arguments.size() - 3),
                            spec_text, writer, options, solver));
  std::string out = report.same() ? "same\n" : "not proven\n";
  for (const auto &function : report.functions) {
    absl::StrAppend(&out, LinesOf(function));
  }
  for (const std::string &difference : report.differences) {
    absl::StrAppend(&out, "may differ: ", difference, "\n");
  }
  for (const auto &[pair, means] : report.assumptions) {
    absl::StrAppend(&out, "pair: ", pair, "\n");
    std::string_view how = pair.starts_with("owed ") ? "owed: " : "assumed: ";
    for (const std::string &each : means) {
      absl::StrAppend(&out, how, each, "\n");
    }
  }
  absl::StrAppend(&out, solver.questions(), " questions\n");
  return bedrock::WriteStringToFile(files[1], out);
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
