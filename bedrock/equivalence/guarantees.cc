// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/guarantees.h"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/equivalence/cut.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/proof/stand_ins.h"
#include "bedrock/proof/verdict.h"
#include "bedrock/status.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

// The symbols of a ClaimsOf, as `program` writes them.
struct Claims {
  std::string real;
  std::string stand_in;
  std::array<std::string, kClaims.size()> claims = {};
};

// In quotation marks if a symbol has other characters than a name.
std::string WithoutQuotes(std::string_view symbol) {
  return std::string(
      symbol.starts_with('"') ? symbol.substr(1, symbol.size() - 2) : symbol);
}

absl::StatusOr<Claims> ClaimsIn(std::string_view program) {
  static const absl::NoDestructor<RE2> kNames(
      R"re((?m)^@"?_ZN7bedrock8ClaimsOfI.*E6kNamesE"? = .*\{ ptr @("[^"]+"|[\w.$-]+), ptr @("[^"]+"|[\w.$-]+), ptr @("[^"]+"|[\w.$-]+), ptr @("[^"]+"|[\w.$-]+), ptr @("[^"]+"|[\w.$-]+), ptr @("[^"]+"|[\w.$-]+) \})re");
  Claims claims;
  auto &[first, second, third, fourth] = claims.claims;
  std::string_view left = program;
  if (!RE2::FindAndConsume(&left, *kNames, &claims.real, &claims.stand_in,
                           &first, &second, &third, &fourth)) {
    return InvalidArgumentErrorBuilder() << "no ClaimsOf in the program";
  }
  if (RE2::PartialMatch(left, *kNames)) {
    return InvalidArgumentErrorBuilder() << "more than one ClaimsOf";
  }
  return claims;
}

// What `symbol` comes to. The same in two programs is the same text.
absl::StatusOr<std::string> CodeOf(std::string_view program,
                                   const std::string &symbol) {
  ASSIGN_OR_RETURN(Cut cut,
                   CutOf(program, absl::StrCat("true ", symbol), symbol));
  return cut.program;
}

// A function that has a StandInFor, and which of the proofs is of its
// guarantee.
struct OfGuarantee {
  std::string function;
  std::string stand_in;
  size_t proof;
};

// That `proof` is of the function and its guarantee as `program` has them.
absl::Status IsOfSame(std::string_view program, const OfGuarantee &guarantee,
                      const ProofOfGuarantee &proof) {
  for (const std::string &symbol : {guarantee.function, guarantee.stand_in}) {
    ASSIGN_OR_RETURN(std::string here, CodeOf(program, symbol));
    absl::StatusOr<std::string> there = CodeOf(proof.program, symbol);
    if (there.ok() && *there == here) continue;
    return InvalidArgumentErrorBuilder()
           << "the proof of " << guarantee.function << " is of another "
           << (symbol == guarantee.function ? "function" : "guarantee");
  }
  return absl::OkStatus();
}

// Whether `report` says that `claim` is proven.
bool IsSame(std::string_view report, std::string_view claim) {
  return report.starts_with("same\n") &&
         absl::StrContains(report, absl::StrCat("\nsame ", claim, ":"));
}

// Whether `report` has a case of the solver in which `claim` returns false.
// That it came to a limit is none, nor that something else fails.
bool HasCaseAgainst(std::string_view report, std::string_view claim) {
  std::string place = absl::StrCat("  ", claim, "/");
  return report.starts_with("not proven\n") &&
         absl::c_any_of(
             absl::StrSplit(report, '\n'), [&](std::string_view line) {
               return line.starts_with(place) &&
                      absl::StrContains(line, ": the results differ: ") &&
                      !line.ends_with("(the solver has no answer)");
             });
}

// The pairs of `report`.
std::vector<std::string_view> PairsOf(std::string_view report) {
  std::vector<std::string_view> pairs;
  for (std::string_view line : absl::StrSplit(report, '\n')) {
    if (absl::ConsumePrefix(&line, "pair: ")) pairs.push_back(line);
  }
  return pairs;
}

// The first pair of `report` that says something of who calls the function, for
// which the guarantee would have no word, or that is of a kind not known here.
std::optional<std::string_view> PairOfCallers(std::string_view report) {
  // What is left to prove in the function itself, which its `todo` file has.
  constexpr std::array<std::string_view, 6> kOfItsOwn = {
      "memory", "unset_or_null", "alignment", "call", "product", "rests_on"};
  for (std::string_view pair : PairsOf(report)) {
    std::string_view kind = pair.substr(0, pair.find(' '));
    if (!absl::c_linear_search(kOfItsOwn, kind)) return pair;
  }
  return std::nullopt;
}

// That `report` has the verdict that `claim` of `function` needs.
absl::Status IsAsNeeded(const std::string &function, std::string_view claim,
                        std::string_view report) {
  if (claim != kDisproved) {
    if (IsSame(report, claim)) return absl::OkStatus();
    return InvalidArgumentErrorBuilder()
           << claim << " of " << function << " is not proven";
  }
  if (HasCaseAgainst(report, claim)) return absl::OkStatus();
  return InvalidArgumentErrorBuilder()
         << "nothing shows that " << function
         << " ever answers a call that its guarantee allows, so what is proven "
            "of it may be of nothing";
}

// The pairs of what `proof` leaves to prove of its function. Each is one of a
// claim that is proven: the test of that claim has a list of them.
absl::btree_set<std::string_view> LeftToProve(const ProofOfGuarantee &proof) {
  absl::btree_set<std::string_view> left;
  for (const auto &claim : std::span(proof.claims).first(kClaims.size() - 1)) {
    for (std::string_view pair : PairsOf(claim.report)) left.insert(pair);
  }
  return left;
}

// That the claim which is disproved takes for granted no more than the others:
// of it there is no list.
absl::Status IsAllInLists(const std::string &function,
                          const ProofOfGuarantee &proof) {
  absl::btree_set<std::string_view> left = LeftToProve(proof);
  for (std::string_view pair : PairsOf(proof.claims.back().report)) {
    if (left.contains(pair)) continue;
    return InvalidArgumentErrorBuilder()
           << kDisproved << " of " << function
           << " takes for granted what no list has: `" << pair << "`";
  }
  return absl::OkStatus();
}

// That each claim is proven, of nothing but what the guarantee says.
absl::Status IsProven(const std::string &function,
                      const ProofOfGuarantee &proof) {
  for (size_t i = 0; i < kClaims.size(); ++i) {
    const auto &[spec_text, report] = proof.claims.at(i);
    std::string_view claim = kClaims.at(i);
    RETURN_IF_ERROR(IsAsNeeded(function, claim, report));
    ASSIGN_OR_RETURN(
        Spec spec, ParseSpec(spec_text, std::nullopt, SpecWriter::kGuarantees));
    if (claim == kDisproved && !spec.from_entry.contains(std::string(claim))) {
      return InvalidArgumentErrorBuilder()
             << "a case against " << claim << " of " << function
             << " may begin in a loop, where no call has to come; fix: a line "
                "`from_entry "
             << claim << "` in its specification";
    }
    bool is_all_proven = spec.required.empty() && spec.trusted.empty() &&
                         spec.cases.empty() && spec.fields.empty() &&
                         spec.allocators.empty() && spec.releasers.empty() &&
                         absl::c_none_of(spec.stand_ins, [](const auto &of) {
                           return of.second.empty();
                         });
    if (!is_all_proven) {
      return InvalidArgumentErrorBuilder()
             << claim << " of " << function
             << " is proven of less than the guarantee says: its specification "
                "has a line that takes something for granted";
    }
    if (auto pair = PairOfCallers(report)) {
      return InvalidArgumentErrorBuilder()
             << claim << " of " << function
             << " is proven of less than the guarantee says: `" << *pair
             << "` is what no caller is asked for";
    }
  }
  return IsAllInLists(function, proof);
}

// The lines of ProvenIn below that of the function of `proof`.
std::string WhatItSays(const ProofOfGuarantee &proof) {
  std::string lines;
  absl::btree_set<std::string_view> left = LeftToProve(proof);
  if (!left.empty()) absl::StrAppend(&lines, "  assumes ", left.size(), "\n");
  for (std::string_view pair : left) {
    absl::StrAppend(&lines, "  left: ", pair, "\n");
  }
  std::string by = absl::StrCat(" by ", kClaims[0], ": ");
  for (std::string_view line : absl::StrSplit(proof.claims[0].report, '\n')) {
    if (!absl::ConsumePrefix(&line, "of: ")) continue;
    std::pair<std::string_view, std::string_view> of =
        absl::StrSplit(line, absl::MaxSplits(by, 1));
    absl::StrAppend(&lines, "  goes into ", of.first, ": ", of.second, "\n");
  }
  return lines;
}

// Each function of a StandInFor in `program`, with its proof, which is of both
// as they are there.
absl::StatusOr<std::vector<OfGuarantee>> GuaranteesIn(
    std::string_view program, std::span<const ProofOfGuarantee> proofs) {
  absl::btree_map<std::string, size_t> by_function;
  for (size_t i = 0; i < proofs.size(); ++i) {
    ASSIGN_OR_RETURN(Claims claims, ClaimsIn(proofs[i].program));
    by_function.emplace(WithoutQuotes(claims.real), i);
  }
  ASSIGN_OR_RETURN(auto stand_ins, StandInsIn(program));
  std::vector<OfGuarantee> guarantees;
  for (const auto &[function, stand_in] : stand_ins) {
    auto found = by_function.find(function);
    if (found == by_function.end()) {
      return InvalidArgumentErrorBuilder()
             << "no proof of the guarantee of " << function;
    }
    RETURN_IF_ERROR(IsProven(function, proofs[found->second]));
    guarantees.push_back(
        {.function = function, .stand_in = stand_in, .proof = found->second});
    RETURN_IF_ERROR(
        IsOfSame(program, guarantees.back(), proofs[found->second]));
  }
  if (guarantees.size() != proofs.size()) {
    return InvalidArgumentErrorBuilder()
           << proofs.size() << " proofs of guarantees, and "
           << guarantees.size() << " stand-ins made of them";
  }
  return guarantees;
}

}  // namespace

absl::StatusOr<std::string> NameClaims(std::string_view program) {
  static const absl::NoDestructor<RE2> kSymbol(R"re(@("[^"]+"|[\w.$-]+))re");
  ASSIGN_OR_RETURN(Claims claims, ClaimsIn(program));
  std::string named;
  std::string_view left = program;
  std::string_view symbol;
  for (std::string_view rest = left;
       RE2::FindAndConsume(&rest, *kSymbol, &symbol); left = rest) {
    absl::StrAppend(&named,
                    left.substr(0, left.size() - rest.size() - symbol.size()));
    const std::string *absl_nonnull found = absl::c_find(claims.claims, symbol);
    if (found != claims.claims.end()) {
      symbol = kClaims.at(static_cast<size_t>(found - claims.claims.begin()));
    } else if (absl::c_linear_search(kClaims, symbol)) {
      return InvalidArgumentErrorBuilder()
             << "the program has a name for itself that is of a claim: "
             << symbol;
    }
    absl::StrAppend(&named, symbol);
  }
  absl::StrAppend(&named, left);
  return named;
}

absl::StatusOr<std::string> ProvenIn(std::string_view program,
                                     std::span<const ProofOfGuarantee> proofs) {
  ASSIGN_OR_RETURN(std::vector<OfGuarantee> guarantees,
                   GuaranteesIn(program, proofs));
  std::string report = "same\n";
  for (const OfGuarantee &guarantee : guarantees) {
    absl::StrAppend(&report, "proven ", guarantee.function, "\n",
                    WhatItSays(proofs[guarantee.proof]));
  }
  return report;
}

absl::StatusOr<std::string> ProvenByCrux(std::string_view list,
                                         std::string_view output,
                                         std::string_view replaced) {
  Verdict verdict = Judge("merged", output, "");
  if (!verdict.green) {
    return InvalidArgumentErrorBuilder()
           << "crux has not proven the guarantees: " << verdict.report;
  }
  std::vector<std::string_view> assumed =
      absl::StrSplit(replaced, '\n', absl::SkipEmpty());
  std::vector<std::string_view> proven;
  for (std::string_view line : absl::StrSplit(list, '\n')) {
    if (absl::ConsumePrefix(&line, "proved ")) proven.push_back(line);
    if (line.starts_with("global ")) assumed.push_back(line);
  }
  std::string report = "same\n";
  for (std::string_view symbol : proven) {
    absl::StrAppend(&report, "proven ", symbol, "\n");
    if (assumed.empty()) continue;
    absl::StrAppend(&report, "  assumes ", assumed.size(), "\n");
  }
  return report;
}

absl::StatusOr<Cut> UseGuarantees(std::string_view program,
                                  std::string_view spec,
                                  std::span<const ProofOfGuarantee> proofs) {
  ASSIGN_OR_RETURN(std::vector<OfGuarantee> guarantees,
                   GuaranteesIn(program, proofs));
  // The lines below may say that a guarantee is proven. None of the author's
  // may.
  RETURN_IF_ERROR(ParseSpec(spec, program).status());
  Cut over = {.spec = absl::StrCat(spec, "\n")};
  for (const OfGuarantee &guarantee : guarantees) {
    absl::StrAppend(&over.spec, "stand_in ", guarantee.stand_in, " of ",
                    guarantee.function, "\n");
  }
  ASSIGN_OR_RETURN(over.program, UseStandIns(program, /*may_be_unused=*/false));
  return over;
}

}  // namespace bedrock
