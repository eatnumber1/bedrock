// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Shows that a proof of a function (equivalence_main.cc) could fail: makes
// small wrong changes of the new version (mutant.h), and writes to OUT those
// that are still proven to do the same.
//   mutants_main Z3 BEFORE.ll NOW.ll SPEC FUNCTION EACH OUT
// With an EACH of more than 1 it takes each so many-th change. Whoever reads
// OUT has to say of each line why the change does nothing.
#include <atomic>
#include <cstddef>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/fixed_array.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/mutant.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"
#include "bedrock/thread.h"

namespace {

using bedrock::Compare;
using bedrock::CompareOptions;
using bedrock::Module;
using bedrock::Mutant;
using bedrock::ParseModule;
using bedrock::Report;
using bedrock::Solver;
using bedrock::Spec;

// chosen: the CPUs of a small machine.
constexpr size_t kThreads = 4;
// chosen: a change is found when the proof of the function as it is does not
// hold for it. That proof has no more steps than this, so more would only take
// longer to find the change.
constexpr int kStepsOfLong = 10'000'000;

absl::Status Run(std::span<const std::string> arguments) {
  // source: the line below that says how to call it.
  constexpr size_t kFunction = 4;
  // source: the same line.
  constexpr size_t kEach = 5;
  // source: the same line.
  constexpr size_t kOut = 6;
  // source: the same line.
  constexpr size_t kCount = 7;
  size_t each = 0;
  if (arguments.size() != kCount ||
      !absl::SimpleAtoi(arguments[kEach], &each) || each == 0) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "Z3 BEFORE.ll NOW.ll SPEC FUNCTION EACH OUT";
  }
  std::string only = arguments[kFunction];
  ASSIGN_OR_RETURN(std::string before_text,
                   bedrock::ReadFileToString(arguments[1]));
  ASSIGN_OR_RETURN(std::string now_text,
                   bedrock::ReadFileToString(arguments[2]));
  ASSIGN_OR_RETURN(std::string spec_text,
                   bedrock::ReadFileToString(arguments[3]));
  ASSIGN_OR_RETURN(Module before, ParseModule(before_text));
  ASSIGN_OR_RETURN(Module now, ParseModule(now_text));
  ASSIGN_OR_RETURN(Spec spec, bedrock::ParseSpec(spec_text));
  auto function = now.functions.find(only);
  if (function == now.functions.end()) {
    return bedrock::NotFoundErrorBuilder() << "no function " << only;
  }
  // What a proof of this function reads of the old program.
  std::vector<std::string> roots = {only};
  for (const auto &[of, predicates] : spec.required) {
    roots.insert(roots.end(), predicates.begin(), predicates.end());
  }
  for (const auto *of_blocks : {&spec.held, &spec.following}) {
    for (const auto &[at, predicates] : *of_blocks) {
      roots.insert(roots.end(), predicates.begin(), predicates.end());
    }
  }
  Module old_part = OnlyFor(before, roots);
  Module new_part = OnlyFor(now, {only});
  Solver solver(arguments[0], kStepsOfLong);
  CompareOptions options = {.threads = 1, .only = only, .all_failures = false};
  ASSIGN_OR_RETURN(Report whole,
                   Compare(old_part, new_part, spec, solver, options));
  if (!whole.same()) {
    return bedrock::FailedPreconditionErrorBuilder()
           << only << " is not proven as it is";
  }

  std::vector<Mutant> mutants;
  std::vector<Mutant> all = MutantsOf(function->second);
  for (size_t i = 0; i < all.size(); i += each) {
    mutants.push_back(std::move(all[i]));
  }
  absl::FixedArray<absl::StatusOr<bool>> survives(mutants.size());
  {
    std::atomic<size_t> next = 0;
    std::vector<bedrock::Thread> workers;
    for (size_t i = 0; i < kThreads; ++i) {
      auto work = [&] {
        for (size_t at = next++; at < mutants.size(); at = next++) {
          Module changed = new_part;
          mutants[at].change(changed.functions.at(only));
          absl::StatusOr<Report> report =
              Compare(old_part, changed, spec, solver, options);
          if (report.ok()) {
            survives[at] = report->same();
          } else {
            survives[at] = report.status();
          }
        }
      };
      ASSIGN_OR_RETURN(bedrock::Thread worker,
                       bedrock::Thread::Start({.name = "mutants"}, work));
      workers.push_back(std::move(worker));
    }
  }
  std::string out;
  size_t found = 0;
  for (size_t i = 0; i < mutants.size(); ++i) {
    ASSIGN_OR_RETURN(bool is_same, survives[i]);
    if (is_same) {
      absl::StrAppend(&out, "not found: ", mutants[i].name, "\n");
    } else {
      ++found;
    }
  }
  return bedrock::WriteStringToFile(
      arguments[kOut],
      absl::StrCat("found ", found, " of ", mutants.size(), "\n", out));
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::vector<std::string> arguments(given.begin(), given.end());
  absl::Status status = Run(arguments);
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "mutants: %s\n", status.ToString());
  return 1;
}
