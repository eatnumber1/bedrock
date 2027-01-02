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
#include "absl/base/thread_annotations.h"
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
#include "absl/synchronization/mutex.h"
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

// What is proven of a program, in parts: whether the `claim`-th, from 0, holds
// for one with a change. Several threads ask at once.
struct Proof {
  size_t claims = 1;
  absl::AnyInvocable<absl::StatusOr<bool>(const Module &, size_t claim) const>
      holds;
};

// What the proof of one change came to so far.
struct Tried {
  std::atomic<bool> is_found = false;
  absl::Mutex mutex;
  absl::Status error ABSL_GUARDED_BY(mutex);
};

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

// Asks the `claim`-th of `changed`, which has the change of `its`.
void Try(const Module &changed, const Proof &proof, size_t claim, Tried &its) {
  absl::StatusOr<bool> holds = proof.holds(changed, claim);
  if (!holds.ok()) {
    absl::MutexLock lock(its.mutex);
    its.error.Update(holds.status());
  } else if (!*holds) {
    its.is_found = true;
  }
}

// What changes of `only` are still proven, by `proof`, and how many are not.
// `program` has `only`, and is proven as it is. Each claim is asked of all the
// changes before the next one is, and of none that is found: so a claim that
// takes long is asked only of the few that are left, by all the threads.
absl::StatusOr<std::string> TryAll(const Module &program,
                                   const std::string &only, size_t each,
                                   const Proof &proof) {
  std::vector<Mutant> mutants = SomeMutantsOf(program.functions.at(only), each);
  absl::FixedArray<Tried> tried(mutants.size());
  {
    std::atomic<size_t> next = 0;
    size_t end = mutants.size() * proof.claims;
    std::vector<bedrock::Thread> workers;
    for (size_t i = 0; i < kThreads; ++i) {
      auto work = [&] {
        for (size_t at = next++; at < end; at = next++) {
          size_t mutant = at % mutants.size();
          if (tried[mutant].is_found) continue;
          Module changed = program;
          mutants[mutant].change(changed.functions.at(only));
          Try(changed, proof, at / mutants.size(), tried[mutant]);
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
    if (tried[i].is_found) {
      ++found;
      continue;
    }
    absl::MutexLock lock(tried[i].mutex);
    RETURN_IF_ERROR(tried[i].error);
    absl::StrAppend(&out, "not found: ", mutants[i].name, "\n");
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
      new_part, only, each,
      {.holds = [&](const Module &changed, size_t) -> absl::StatusOr<bool> {
        ASSIGN_OR_RETURN(Report report,
                         Compare(old_part, changed, spec, solver, options));
        return IsStillProven(report, whole.pairs());
      }});
}

// Of a line "same CLAIM: 4 places, 12 paths" of equivalence_main, the 12, or 0
// if it does not say.
int PathsIn(std::string_view line) {
  std::vector<std::string_view> words = absl::StrSplit(line, ' ');
  int paths = 0;
  return absl::SimpleAtoi(words[words.size() - 2], &paths) ? paths : 0;
}

// The claims of `spec` that come to `function`, from the one whose proof has
// the fewest paths, as that takes least. Each claim has to be proven in
// `proof`, a report of equivalence_main.
absl::StatusOr<std::vector<std::string>> ClaimsOn(const std::string &function,
                                                  std::string_view proof,
                                                  std::string_view program,
                                                  std::string_view spec_text,
                                                  const Spec &spec) {
  std::vector<std::string_view> lines = absl::StrSplit(proof, '\n');
  if (lines[0] != "same") return NotProven("the program");
  std::vector<std::pair<int, std::string>> claims;
  for (const std::string &claim : spec.proved) {
    std::string proven = absl::StrCat("same ", claim, ": ");
    auto line = absl::c_find_if(
        lines, [&](std::string_view each) { return each.starts_with(proven); });
    if (line == lines.end()) return NotProven(claim);
    ASSIGN_OR_RETURN(bedrock::Cut cut,
                     bedrock::CutOf(program, spec_text, claim));
    // As in the line that defines it.
    if (absl::StrContains(cut.program, absl::StrCat("@", function, "("))) {
      claims.emplace_back(PathsIn(*line), claim);
    }
  }
  absl::c_sort(claims);
  std::vector<std::string> names;
  names.reserve(claims.size());
  for (auto &[paths, claim] : claims) names.push_back(std::move(claim));
  return names;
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
  return TryAll(program, only, each,
                {.claims = claims.size(),
                 .holds = [&](const Module &changed,
                              size_t claim) -> absl::StatusOr<bool> {
                   ASSIGN_OR_RETURN(Report said, Prove(changed, spec, solver,
                                                       {.only = claims[claim],
                                                        .all_failures = false,
                                                        .of_a_cut = true}));
                   return IsStillProven(said, pairs);
                 }});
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
