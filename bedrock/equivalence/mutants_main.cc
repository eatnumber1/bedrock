// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Shows that a proof of a function (equivalence_main.cc) could fail: makes
// small wrong changes (mutant.h), and writes to OUT those still proven:
//   mutants_main Z3 BEFORE.ll NOW.ll SPEC FUNCTION EACH OUT
//   mutants_main --proof=REPORT Z3 PROGRAM.ll SPEC FUNCTION EACH OUT
// The second is of a property, where REPORT is what equivalence_main wrote of
// the cut PROGRAM.ll and SPEC (cut.h): what it has of the program as it is, and
// of a claim that does not come to FUNCTION, is not proven again.
// With an EACH of more than 1 it takes each so many-th change. README.md says
// what to do with a line of OUT.
#include <atomic>
#include <cstddef>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/container/fixed_array.h"
#include "absl/functional/any_invocable.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/cut.h"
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
// longer to find the change. Of two programs: what REPORT says of one is with
// the steps of equivalence_main.
constexpr int kStepsOfLong = 60'000'000;

// Asks it of a program with a change, by several threads at once.
using Proof = absl::AnyInvocable<absl::StatusOr<bool>(const Module &) const>;

// Each `each`-th.
std::vector<Mutant> SomeMutantsOf(const Function &function, size_t each) {
  std::vector<Mutant> some;
  std::vector<Mutant> all = MutantsOf(function);
  for (size_t i = 0; i < all.size(); i += each) {
    some.push_back(std::move(all[i]));
  }
  return some;
}

absl::Status IsThere(const Module &program, const std::string &function) {
  if (program.functions.contains(function)) return absl::OkStatus();
  return bedrock::NotFoundErrorBuilder() << "no function " << function;
}

absl::Status NotProven(std::string_view name) {
  return bedrock::FailedPreconditionErrorBuilder()
         << name << " is not proven as it is";
}

// Whether `changed` is proven and takes no more for granted than `pairs`, those
// of the program as it is: a property_test fails for a pair that its todo file
// does not have.
bool IsStillProven(const Report &changed,
                   const absl::btree_set<std::string> &pairs) {
  return changed.same() && absl::c_includes(pairs, changed.pairs());
}

// What changes of `only` are still proven, by `prove`, and how many are not.
// `program` has `only`, and is proven as it is.
absl::StatusOr<std::string> TryAll(const Module &program,
                                   const std::string &only, size_t each,
                                   const Proof &prove) {
  std::vector<Mutant> mutants = SomeMutantsOf(program.functions.at(only), each);
  absl::FixedArray<absl::StatusOr<bool>> survives(mutants.size());
  {
    std::atomic<size_t> next = 0;
    std::vector<bedrock::Thread> workers;
    for (size_t i = 0; i < kThreads; ++i) {
      auto work = [&] {
        for (size_t at = next++; at < mutants.size(); at = next++) {
          Module changed = program;
          mutants[at].change(changed.functions.at(only));
          survives[at] = prove(changed);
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

// `mutants_main Z3 BEFORE.ll NOW.ll SPEC FUNCTION EACH OUT`, without OUT.
absl::StatusOr<std::string> OfTwo(std::span<const std::string> files,
                                  const std::string &only, size_t each) {
  ASSIGN_OR_RETURN(std::string first, bedrock::ReadFileToString(files[1]));
  ASSIGN_OR_RETURN(std::string second, bedrock::ReadFileToString(files[2]));
  ASSIGN_OR_RETURN(std::string spec_text, bedrock::ReadFileToString(files[3]));
  Solver solver(files[0], kStepsOfLong);
  CompareOptions options = {.only = only, .all_failures = false};
  ASSIGN_OR_RETURN(Spec spec,
                   bedrock::ParseSpecOfTwo(spec_text, first, second));
  std::vector<std::string> entries = bedrock::RootsOf(spec);
  ASSIGN_OR_RETURN(Module before, ParseModule(first, entries));
  ASSIGN_OR_RETURN(Module now, ParseModule(second, entries));
  // What a proof of this function reads of the old program.
  std::vector<std::string> roots = {only};
  absl::c_move(bedrock::PredicatesOf(spec), std::back_inserter(roots));
  Module old_part = OnlyFor(before, roots);
  Module new_part = OnlyFor(now, std::span(&only, 1));
  RETURN_IF_ERROR(IsThere(new_part, only));
  ASSIGN_OR_RETURN(Report whole,
                   Compare(old_part, new_part, spec, solver, options));
  if (!whole.same()) return NotProven(only);
  return TryAll(
      new_part, only, each, [&](const Module &changed) -> absl::StatusOr<bool> {
        ASSIGN_OR_RETURN(Report report,
                         Compare(old_part, changed, spec, solver, options));
        return IsStillProven(report, whole.pairs());
      });
}

// The claims of `spec` that come to `function`. Each claim has to be proven in
// `proof`, a report of equivalence_main.
absl::StatusOr<std::vector<std::string>> ClaimsOn(const std::string &function,
                                                  std::string_view proof,
                                                  std::string_view program,
                                                  std::string_view spec_text,
                                                  const Spec &spec) {
  std::vector<std::string_view> lines = absl::StrSplit(proof, '\n');
  if (lines[0] != "same") return NotProven("the program");
  std::vector<std::string> claims;
  for (const std::string &claim : spec.proved) {
    std::string proven = absl::StrCat("same ", claim, ": ");
    if (absl::c_none_of(lines, [&](std::string_view line) {
          return line.starts_with(proven);
        })) {
      return NotProven(claim);
    }
    ASSIGN_OR_RETURN(bedrock::Cut cut,
                     bedrock::CutOf(program, spec_text, claim));
    // As in the line that defines it.
    if (absl::StrContains(cut.program, absl::StrCat("@", function, "("))) {
      claims.push_back(claim);
    }
  }
  return claims;
}

// What `proof`, a report of equivalence_main, takes for granted.
absl::btree_set<std::string> PairsOf(std::string_view proof) {
  absl::btree_set<std::string> pairs;
  for (std::string_view line : absl::StrSplit(proof, '\n')) {
    if (absl::ConsumePrefix(&line, "pair: ")) pairs.emplace(line);
  }
  return pairs;
}

// `mutants_main --proof=REPORT Z3 PROGRAM.ll SPEC FUNCTION EACH OUT`, without
// OUT.
absl::StatusOr<std::string> OfAProperty(const std::string &report,
                                        std::span<const std::string> files,
                                        const std::string &only, size_t each) {
  ASSIGN_OR_RETURN(std::string proof, bedrock::ReadFileToString(report));
  ASSIGN_OR_RETURN(std::string text, bedrock::ReadFileToString(files[1]));
  ASSIGN_OR_RETURN(std::string spec_text, bedrock::ReadFileToString(files[2]));
  Solver solver(files[0]);
  ASSIGN_OR_RETURN(Spec spec, bedrock::ParseSpec(spec_text, text));
  ASSIGN_OR_RETURN(
      Module program,
      ParseWhatIsKnown(text, bedrock::RootsOf(spec), bedrock::TrustedOf(spec)));
  RETURN_IF_ERROR(IsThere(program, only));
  ASSIGN_OR_RETURN(std::vector<std::string> claims,
                   ClaimsOn(only, proof, text, spec_text, spec));
  absl::btree_set<std::string> pairs = PairsOf(proof);
  return TryAll(
      program, only, each, [&](const Module &changed) -> absl::StatusOr<bool> {
        for (const std::string &claim : claims) {
          ASSIGN_OR_RETURN(
              Report said,
              Prove(changed, spec, solver,
                    {.only = claim, .all_failures = false, .of_a_cut = true}));
          if (!IsStillProven(said, pairs)) return false;
        }
        return true;
      });
}

absl::Status Run(std::span<const std::string> arguments) {
  std::string_view report;
  if (!arguments.empty()) {
    report = arguments[0];
    if (absl::ConsumePrefix(&report, "--proof=")) {
      arguments = arguments.subspan(1);
    } else {
      report = {};
    }
  }
  // source: the lines above that say how to call it.
  constexpr size_t kOfTwo = 7;
  // FUNCTION EACH OUT.
  constexpr size_t kLast = 3;
  bool is_of_two = report.empty();
  size_t each = 0;
  if (arguments.size() != (is_of_two ? kOfTwo : kOfTwo - 1) ||
      !absl::SimpleAtoi(arguments.last(2)[0], &each) || each == 0) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "Z3 BEFORE.ll NOW.ll SPEC FUNCTION EACH OUT, or "
              "--proof=REPORT Z3 PROGRAM.ll SPEC FUNCTION EACH OUT";
  }
  std::span<const std::string> files =
      arguments.first(arguments.size() - kLast);
  const std::string &only = arguments.last(kLast)[0];
  ASSIGN_OR_RETURN(std::string found,
                   is_of_two
                       ? OfTwo(files, only, each)
                       : OfAProperty(std::string(report), files, only, each));
  return bedrock::WriteStringToFile(arguments.back(), found);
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
