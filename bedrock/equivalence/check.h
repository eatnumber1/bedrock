// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whether two versions of a program do the same (README.md).
#ifndef BEDROCK_EQUIVALENCE_CHECK_H_
#define BEDROCK_EQUIVALENCE_CHECK_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"

namespace bedrock {

struct FunctionReport {
  std::string name = {};  // the old one, and the case if there are several
  // Why the two may differ. None: they are proven to do the same.
  std::vector<std::string> failures = {};
  int places = 0;  // where the two are compared
  int paths = 0;   // between two such places
  // The functions and blocks of these places, in the old version.
  absl::btree_set<std::pair<std::string, std::string>> stops = {};
  // Of a property (property.h): what may be undefined for all that is known,
  // and the innermost function there, with each place.
  absl::btree_map<std::pair<std::string, std::string>,
                  absl::btree_set<std::string>>
      granted = {};
  // The functions that are taken to give what LLVM's `allocsize` says.
  absl::btree_set<std::string> sized = {};
  // Of a claim: the functions that it is said to be of, and whether its proof
  // never comes to them. kFails: the solver has shown a way.
  absl::btree_map<std::string, Answer> never_in = {};
  // Those of them that a way may not have been in: one to the end of the claim,
  // or one that ends where what is trusted of a call, or what a stand-in
  // assumes, does not hold.
  absl::btree_set<std::string> passed_by = {};
  // Of a claim that is proven: each of them, and how much of it.
  std::vector<std::string> of = {};
};

struct Report {
  std::vector<FunctionReport> functions = {};
  // In what the two may differ all the same, as the specification says.
  std::vector<std::string> differences = {};
  // What the proof takes for granted, and so what is left to prove. Each has
  // the pair that a `todo` file lists, `KIND FUNCTION` or, of a member, `KIND
  // TYPE member N`, and behind it all that this means in these programs. So
  // nothing is taken for granted that no list has. A pair that begins with
  // `owed` is no trust: a proof of it has to come.
  absl::btree_map<std::string, absl::btree_set<std::string>> assumptions = {};

  bool same() const;
  absl::btree_set<std::string> pairs() const;
  void Assume(std::string_view pair, std::string_view means);
};

struct CompareOptions {
  size_t threads = 1;
  // The old name of a function: nothing else is compared.
  std::optional<std::string> only = std::nullopt;
  // Whether to go on after a failure, for the others, and for the functions
  // after one that is not proven.
  bool all_failures = true;
  // If not empty, each function goes on until there is a case of a failure that
  // has this in it. What is undefined on a way is a failure, and after it the
  // way goes on for what is defined there. So each other case is one of a
  // program that did nothing of the kind before. A way ends where the prover
  // does not know what it does.
  std::string until = {};
  // The program of a property is a cut (cut.h): what is trusted and no proof
  // of this claim comes to is not in it. The cut has checked that one does.
  bool of_a_cut = false;
};

// Compares the entries of `spec` and all that they may call. No stand-in may be
// used in either (stand_ins.h): where the specification follows into it, a
// version that leaves the assembly out could be the same.
absl::StatusOr<Report> Compare(const Module &before, const Module &now,
                               const Spec &spec, Solver &solver,
                               const CompareOptions &options);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_CHECK_H_
