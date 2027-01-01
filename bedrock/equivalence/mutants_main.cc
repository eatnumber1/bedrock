// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Shows that a proof of a function (equivalence_main.cc) could fail: makes
// small wrong changes of the new version (mutant.h), and writes to OUT those
// that are still proven to do the same.
//   mutants_main Z3 BEFORE.ll NOW.ll SPEC FUNCTION EACH OUT
//   mutants_main Z3 PROGRAM.ll SPEC FUNCTION EACH OUT
// The second is of a property: those of which it is still proven. FUNCTION is
// then any that the proof comes to.
// With an EACH of more than 1 it takes each so many-th change. Whoever reads
// OUT has to say of each line why the change does nothing.
#include <atomic>
#include <cstddef>
#include <iterator>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/fixed_array.h"
#include "absl/functional/any_invocable.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/mutant.h"
#include "bedrock/equivalence/property.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"
#include "bedrock/thread.h"

namespace {

using bedrock::Compare;
using bedrock::CompareOptions;
using bedrock::Function;
using bedrock::Module;
using bedrock::Mutant;
using bedrock::ParseModule;
using bedrock::ParseWhatIsKnown;
using bedrock::Prove;
using bedrock::Report;
using bedrock::Solver;
using bedrock::Spec;

// chosen: the CPUs of a small machine.
constexpr size_t kThreads = 4;
// chosen: a change is found when the proof of the function as it is does not
// hold for it. That proof has no more steps than this, so more would only take
// longer to find the change. PollMilliseconds takes 48 million at most.
constexpr int kStepsOfLong = 60'000'000;

// Asks it of a program with a change, by several threads at once.
using Proof = absl::AnyInvocable<absl::StatusOr<Report>(const Module &) const>;

// Each `each`-th.
std::vector<Mutant> SomeMutantsOf(const Function &function, size_t each) {
  std::vector<Mutant> some;
  std::vector<Mutant> all = MutantsOf(function);
  for (size_t i = 0; i < all.size(); i += each) {
    some.push_back(std::move(all[i]));
  }
  return some;
}

// Whether `changed` is proven and no more is taken for granted than for
// `whole`: a property_test fails for a pair that its todo file does not have.
absl::StatusOr<bool> IsStillProven(const Proof &prove, const Module &changed,
                                   const Report &whole) {
  ASSIGN_OR_RETURN(Report report, prove(changed));
  return report.same() && absl::c_includes(whole.pairs, report.pairs);
}

// What changes of `only` are still proven, by `prove`, and how many are not.
absl::StatusOr<std::string> TryAll(const Module &program,
                                   const std::string &only, size_t each,
                                   const Proof &prove) {
  auto function = program.functions.find(only);
  if (function == program.functions.end()) {
    return bedrock::NotFoundErrorBuilder() << "no function " << only;
  }
  ASSIGN_OR_RETURN(Report whole, prove(program));
  if (!whole.same()) {
    return bedrock::FailedPreconditionErrorBuilder()
           << only << " is not proven as it is";
  }
  std::vector<Mutant> mutants = SomeMutantsOf(function->second, each);
  absl::FixedArray<absl::StatusOr<bool>> survives(mutants.size());
  {
    std::atomic<size_t> next = 0;
    std::vector<bedrock::Thread> workers;
    for (size_t i = 0; i < kThreads; ++i) {
      auto work = [&] {
        for (size_t at = next++; at < mutants.size(); at = next++) {
          Module changed = program;
          mutants[at].change(changed.functions.at(only));
          survives[at] = IsStillProven(prove, changed, whole);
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
  return absl::StrCat("found ", found, " of ", mutants.size(), "\n", out);
}

absl::Status Run(std::span<const std::string> arguments) {
  // source: the lines above that say how to call it.
  constexpr size_t kOfTwo = 7;
  bool is_of_two = arguments.size() == kOfTwo;
  size_t each = 0;
  // SPEC FUNCTION EACH OUT.
  constexpr size_t kLast = 4;
  if ((!is_of_two && arguments.size() + 1 != kOfTwo) ||
      !absl::SimpleAtoi(arguments.last(2)[0], &each) || each == 0) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "Z3 BEFORE.ll NOW.ll SPEC FUNCTION EACH OUT, or "
              "Z3 PROGRAM.ll SPEC FUNCTION EACH OUT";
  }
  std::span<const std::string> last = arguments.last(kLast);
  const std::string &only = last[1];
  ASSIGN_OR_RETURN(std::string spec_text, bedrock::ReadFileToString(last[0]));
  ASSIGN_OR_RETURN(std::string first, bedrock::ReadFileToString(arguments[1]));
  Solver solver(arguments[0], kStepsOfLong);
  CompareOptions options = {.threads = 1, .all_failures = false};
  std::string found;
  if (is_of_two) {
    options.only = only;
    ASSIGN_OR_RETURN(std::string second,
                     bedrock::ReadFileToString(arguments[2]));
    ASSIGN_OR_RETURN(Spec spec,
                     bedrock::ParseSpecOfTwo(spec_text, first, second));
    std::vector<std::string> entries = bedrock::RootsOf(spec);
    ASSIGN_OR_RETURN(Module before, ParseModule(first, entries));
    ASSIGN_OR_RETURN(Module now, ParseModule(second, entries));
    // What a proof of this function reads of the old program.
    std::vector<std::string> roots = {only};
    absl::c_move(bedrock::PredicatesOf(spec), std::back_inserter(roots));
    Module old_part = OnlyFor(before, roots);
    ASSIGN_OR_RETURN(found, TryAll(OnlyFor(now, std::span(&only, 1)), only,
                                   each, [&](const Module &changed) {
                                     return Compare(old_part, changed, spec,
                                                    solver, options);
                                   }));
  } else {
    ASSIGN_OR_RETURN(Spec spec, bedrock::ParseSpec(spec_text, first));
    ASSIGN_OR_RETURN(Module program,
                     ParseWhatIsKnown(first, bedrock::RootsOf(spec),
                                      bedrock::TrustedOf(spec)));
    ASSIGN_OR_RETURN(found,
                     TryAll(program, only, each, [&](const Module &changed) {
                       return Prove(changed, spec, solver, options);
                     }));
  }
  return bedrock::WriteStringToFile(last.back(), found);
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
