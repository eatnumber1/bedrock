// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/contracts.h"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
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
      R"re((?m)^@"?_ZN7bedrock8ClaimsOfI.*E6kNamesE"? = .*\{ ptr @("[^"]+"|[\w.$-]+), ptr @("[^"]+"|[\w.$-]+), ptr @("[^"]+"|[\w.$-]+), ptr @("[^"]+"|[\w.$-]+), ptr @("[^"]+"|[\w.$-]+) \})re");
  Claims claims;
  auto &[first, second, third] = claims.claims;
  std::string_view left = program;
  if (!RE2::FindAndConsume(&left, *kNames, &claims.real, &claims.stand_in,
                           &first, &second, &third)) {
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

// A function that has a StandInFor, and which of the proofs is of its contract.
struct OfContract {
  std::string function;
  std::string stand_in;
  size_t proof;
};

// That `proof` is of the function and its contract as `program` has them.
absl::Status IsOfSame(std::string_view program, const OfContract &contract,
                      const ProofOfContract &proof) {
  for (const std::string &symbol : {contract.function, contract.stand_in}) {
    ASSIGN_OR_RETURN(std::string here, CodeOf(program, symbol));
    absl::StatusOr<std::string> there = CodeOf(proof.program, symbol);
    if (there.ok() && *there == here) continue;
    return InvalidArgumentErrorBuilder()
           << "the proof of " << contract.function << " is of another "
           << (symbol == contract.function ? "function" : "contract");
  }
  return absl::OkStatus();
}

// The first pair of `report` that says something of who calls the function,
// which its contract has to say in `Requires`, or that is of a kind not known
// here. So are `memory`, `alignment` and `set`: what is there, where, and that
// it is set. And so is `unset_or_null`: a byte that the function may not have
// set is only that.
std::optional<std::string_view> PairOfCallers(std::string_view report) {
  // What is left to prove in the function itself, which its `todo` file has.
  constexpr std::array<std::string_view, 3> kOfItsOwn = {"call", "product",
                                                         "rests_on"};
  for (std::string_view line : absl::StrSplit(report, '\n')) {
    if (!absl::ConsumePrefix(&line, "pair: ")) continue;
    std::string_view kind = line.substr(0, line.find(' '));
    if (!absl::c_linear_search(kOfItsOwn, kind)) return line;
  }
  return std::nullopt;
}

// That each claim is proven, of nothing but what the contract says.
absl::Status IsProven(const std::string &function,
                      const ProofOfContract &proof) {
  for (size_t i = 0; i < kClaims.size(); ++i) {
    const auto &[spec_text, report] = proof.claims.at(i);
    std::string_view claim = kClaims.at(i);
    if (!report.starts_with("same\n") ||
        !absl::StrContains(report, absl::StrCat("\nsame ", claim, ":"))) {
      return InvalidArgumentErrorBuilder()
             << claim << " of " << function << " is not proven";
    }
    ASSIGN_OR_RETURN(
        Spec spec, ParseSpec(spec_text, std::nullopt, SpecWriter::kContracts));
    bool is_all_proven = spec.required.empty() && spec.trusted.empty() &&
                         spec.cases.empty() && spec.fields.empty() &&
                         spec.allocators.empty() && spec.releasers.empty() &&
                         absl::c_none_of(spec.stand_ins, [](const auto &of) {
                           return of.second.empty();
                         });
    if (!is_all_proven) {
      return InvalidArgumentErrorBuilder()
             << claim << " of " << function
             << " is proven of less than the contract says: its specification "
                "has a line that takes something for granted";
    }
    if (auto pair = PairOfCallers(report)) {
      return InvalidArgumentErrorBuilder()
             << claim << " of " << function
             << " is proven of less than the contract says: `" << *pair
             << "` is what no caller is asked for";
    }
  }
  return absl::OkStatus();
}

// Each function of a StandInFor in `program`, with its proof.
absl::StatusOr<std::vector<OfContract>> ContractsIn(
    std::string_view program, std::span<const ProofOfContract> proofs) {
  absl::btree_map<std::string, size_t> by_function;
  for (size_t i = 0; i < proofs.size(); ++i) {
    ASSIGN_OR_RETURN(Claims claims, ClaimsIn(proofs[i].program));
    by_function.emplace(WithoutQuotes(claims.real), i);
  }
  ASSIGN_OR_RETURN(auto stand_ins, StandInsIn(program));
  std::vector<OfContract> contracts;
  for (const auto &[function, stand_in] : stand_ins) {
    auto found = by_function.find(function);
    if (found == by_function.end()) {
      return InvalidArgumentErrorBuilder()
             << "no proof of the contract of " << function;
    }
    RETURN_IF_ERROR(IsProven(function, proofs[found->second]));
    contracts.push_back(
        {.function = function, .stand_in = stand_in, .proof = found->second});
  }
  if (contracts.size() != proofs.size()) {
    return InvalidArgumentErrorBuilder()
           << proofs.size() << " proofs of contracts, and " << contracts.size()
           << " stand-ins made of them";
  }
  return contracts;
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
                                     std::span<const ProofOfContract> proofs) {
  ASSIGN_OR_RETURN(std::vector<OfContract> contracts,
                   ContractsIn(program, proofs));
  std::string report = "same\n";
  for (const OfContract &contract : contracts) {
    absl::StrAppend(&report, "proven ", contract.function, "\n");
  }
  return report;
}

absl::StatusOr<Cut> UseContracts(std::string_view program,
                                 std::string_view spec,
                                 std::span<const ProofOfContract> proofs) {
  ASSIGN_OR_RETURN(std::vector<OfContract> contracts,
                   ContractsIn(program, proofs));
  // The lines below may say that a contract is proven. None of the author's
  // may.
  RETURN_IF_ERROR(ParseSpec(spec, program).status());
  Cut over = {.spec = absl::StrCat(spec, "\n")};
  for (const OfContract &contract : contracts) {
    RETURN_IF_ERROR(IsOfSame(program, contract, proofs[contract.proof]));
    absl::StrAppend(&over.spec, "stand_in ", contract.stand_in, " of ",
                    contract.function, "\n");
  }
  ASSIGN_OR_RETURN(over.program, UseStandIns(program, /*may_be_unused=*/false));
  return over;
}

}  // namespace bedrock
