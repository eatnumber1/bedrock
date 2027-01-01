// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/library_proofs.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "tools/style/plugin_facts.h"

namespace bedrock {
namespace {

using Facts = absl::btree_set<std::string>;
// The facts of each function, by its name or its symbol.
using Functions = absl::btree_map<std::string, Facts>;

// The rest of each fact that begins with `kind`.
std::vector<std::string_view> Of(const Facts &facts, std::string_view kind) {
  std::vector<std::string_view> rest;
  for (std::string_view fact : facts) {
    if (absl::ConsumePrefix(&fact, kind)) rest.push_back(fact);
  }
  return rest;
}

// What is known of a private function without a guarantee.
struct Verdict {
  // Why the proofs of its callers do not prove it.
  std::vector<std::string> owed = {};
  // If nothing is owed: what the proof of each function with a guarantee that
  // comes to it says of it.
  absl::btree_map<std::string, std::string> levels = {};
};

class Library {
 public:
  Library(Functions functions, Functions proven, Functions claimed)
      : functions_(std::move(functions)),
        proven_(std::move(proven)),
        claimed_(std::move(claimed)) {
    for (const auto &[name, facts] : functions_) {
      for (std::string_view symbol : Of(facts, "symbol ")) ++have_[symbol];
    }
  }

  std::string Report() {
    // One that is carried can carry what it calls. So those that only call each
    // other never are.
    bool is_new = true;
    while (is_new) {
      is_new = false;
      for (const auto &[name, facts] : functions_) {
        if (!IsAsked(facts) || carried_.contains(name)) continue;
        Verdict verdict = Judge(facts);
        if (!verdict.owed.empty()) continue;
        carried_.emplace(name, std::move(verdict));
        is_new = true;
      }
    }
    std::string report;
    for (const auto &[name, facts] : functions_) {
      absl::StrAppend(&report, LinesOf(name, facts));
    }
    return report;
  }

 private:
  // The symbol, if it has just one that no other function has. A template has
  // none, and a constructor several, of which a proof may go into another than
  // its caller calls. Two private functions in two files may have one symbol.
  std::optional<std::string> SymbolOf(const Facts &facts) const {
    std::vector<std::string_view> symbols = Of(facts, "symbol ");
    if (symbols.size() != 1 || have_.at(symbols[0]) != 1) return std::nullopt;
    return std::string(symbols[0]);
  }

  static std::string_view WhyNoSymbol(const Facts &facts) {
    return Of(facts, "symbol ").size() == 1 ? "another function has its symbol"
                                            : "no single symbol";
  }

  const Facts *absl_nullable GuaranteeOf(const Facts &facts) const {
    std::optional<std::string> symbol = SymbolOf(facts);
    if (!symbol.has_value()) return nullptr;
    auto found = proven_.find(*symbol);
    return found == proven_.end() ? nullptr : &found->second;
  }

  bool IsAsked(const Facts &facts) const {
    return facts.contains("private") && GuaranteeOf(facts) == nullptr;
  }

  // The functions with a guarantee that come to what `caller` calls, or why
  // that is not known.
  std::vector<std::string> RootsOf(const std::string &caller,
                                   Verdict &verdict) const {
    auto owe = [&](std::string_view why) {
      verdict.owed.push_back(absl::StrCat("called by ", caller, ", ", why));
      return std::vector<std::string>();
    };
    auto found = functions_.find(caller);
    if (found == functions_.end()) return owe("which is not in the list");
    if (GuaranteeOf(found->second) != nullptr) return {caller};
    auto carried = carried_.find(caller);
    if (carried == carried_.end()) return owe("which no guarantee proves");
    std::vector<std::string> roots;
    for (const auto &[root, level] : carried->second.levels) {
      roots.push_back(root);
    }
    return roots;
  }

  // Adds to `verdict` what the proof of `root` says of `symbol`.
  void AddLevel(const std::string &root, std::string_view symbol,
                Verdict &verdict) const {
    std::vector<std::string_view> levels =
        Of(*GuaranteeOf(functions_.at(root)),
           absl::StrCat("goes into ", symbol, ": "));
    if (levels.empty()) {
      verdict.owed.push_back(absl::StrCat(
          "the proof of ", root, " does not say that it goes into it"));
    } else {
      verdict.levels[root] = levels[0];
    }
  }

  Verdict Judge(const Facts &facts) const {
    Verdict verdict;
    if (facts.contains("address taken")) {
      verdict.owed.emplace_back("address taken");
    }
    for (std::string_view why : Of(facts, "callers unknown")) {
      verdict.owed.push_back(absl::StrCat("callers unknown", why));
    }
    std::optional<std::string> symbol = SymbolOf(facts);
    if (!symbol.has_value()) {
      verdict.owed.emplace_back(WhyNoSymbol(facts));
      return verdict;
    }
    std::vector<std::string_view> callers = Of(facts, "called by ");
    if (callers.empty()) verdict.owed.emplace_back("nothing calls it");
    for (std::string_view caller : callers) {
      for (const std::string &root : RootsOf(std::string(caller), verdict)) {
        AddLevel(root, *symbol, verdict);
      }
    }
    return verdict;
  }

  // The line of a private function without a guarantee, and those below it.
  std::string LinesOfPrivate(const std::string &name,
                             const Facts &facts) const {
    auto found = carried_.find(name);
    if (found == carried_.end()) {
      return absl::StrCat("owed ", name, "\n  ",
                          absl::StrJoin(Judge(facts).owed, "\n  "), "\n");
    }
    bool is_all = true;
    bool is_assumed = false;
    std::string by;
    for (const auto &[root, level] : found->second.levels) {
      is_all &= level.starts_with("values all,");
      absl::StrAppend(&by, "  by ", root, ": ", level, "\n");
      for (std::string_view count :
           Of(*GuaranteeOf(functions_.at(root)), "assumes ")) {
        is_assumed = true;
        absl::StrAppend(&by, "  the proof of ", root, " assumes ", count, "\n");
      }
    }
    std::string_view state = is_assumed ? "assumes " : "proven ";
    return absl::StrCat(is_all ? state : "in part ", name, "\n", by);
  }

  static std::string LinesOfGuarantee(const std::string &name,
                                      const Facts &guarantee) {
    std::vector<std::string_view> assumes = Of(guarantee, "assumes ");
    if (assumes.empty()) return absl::StrCat("proven ", name, "\n");
    return absl::StrCat("assumes ", name, "\n  its proof assumes ", assumes[0],
                        "\n");
  }

  std::string LinesOf(const std::string &name, const Facts &facts) const {
    // It says what is to be proven of another.
    if (!Of(facts, "guarantee ").empty()) {
      return absl::StrCat("guarantee ", name, "\n");
    }
    std::string lines;
    std::optional<std::string> symbol = SymbolOf(facts);
    if (const Facts *absl_nullable guarantee = GuaranteeOf(facts)) {
      lines = LinesOfGuarantee(name, *guarantee);
    } else if (facts.contains("private")) {
      lines = LinesOfPrivate(name, facts);
    } else {
      lines = absl::StrCat(
          "owed ", name, "\n  ",
          symbol.has_value() ? "no proven guarantee" : WhyNoSymbol(facts),
          "\n");
    }
    if (!lines.starts_with("proven ")) {
      for (std::string_view body : Of(facts, "body ")) {
        absl::StrAppend(&lines, "  body ", body, "\n");
      }
    }
    if (!symbol.has_value()) return lines;
    if (auto found = claimed_.find(*symbol); found != claimed_.end()) {
      absl::StrAppend(&lines, "  claimed by ",
                      absl::StrJoin(found->second, "\n  claimed by "), "\n");
    }
    return lines;
  }

  Functions functions_;
  Functions proven_;   // by the symbol
  Functions claimed_;  // by the symbol: each target and what it proves
  // How many functions have each symbol.
  absl::btree_map<std::string, int> have_ = {};
  absl::btree_map<std::string, Verdict> carried_ = {};
};

// The records of `text`, each of which is a `kind`.
absl::StatusOr<Functions> Read(std::string_view text, std::string_view kind) {
  PluginFacts all;
  AddPluginFacts(text, all);
  Functions functions;
  for (auto &[record, facts] : all.records) {
    std::string_view name = record;
    if (!absl::ConsumePrefix(&name, kind)) all.refused.push_back(record);
    functions.emplace(name, std::move(facts));
  }
  if (all.refused.empty()) return functions;
  return InvalidArgumentErrorBuilder()
         << "not a line of `" << kind << "...`: " << all.refused[0];
}

// The lines of `report`, if all in it is proven.
absl::StatusOr<std::string_view> LinesIn(std::string_view report) {
  if (absl::ConsumePrefix(&report, "same\n")) return report;
  return InvalidArgumentErrorBuilder() << "not a report of a proof: " << report;
}

// By the symbol of each function that one of `claims` is of.
absl::StatusOr<Functions> Claimed(std::span<const ClaimReport> claims) {
  Functions claimed;
  for (const auto &[target, report] : claims) {
    ASSIGN_OR_RETURN(std::string_view lines, LinesIn(report));
    for (std::string_view line : absl::StrSplit(lines, '\n')) {
      if (!absl::ConsumePrefix(&line, "of: ")) continue;
      // `F by CLAIM: LEVEL`.
      std::pair<std::string_view, std::string_view> of =
          absl::StrSplit(line, absl::MaxSplits(" by ", 1));
      claimed[of.first].insert(absl::StrCat(target, ", ", of.second));
    }
  }
  return claimed;
}

}  // namespace

absl::StatusOr<std::string> LibraryProofs(
    std::string_view functions, std::span<const std::string> guarantees,
    std::span<const ClaimReport> claims) {
  ASSIGN_OR_RETURN(Functions all, Read(functions, "function "));
  ASSIGN_OR_RETURN(Functions claimed, Claimed(claims));
  Functions proven;
  for (const std::string &report : guarantees) {
    ASSIGN_OR_RETURN(std::string_view lines, LinesIn(report));
    ASSIGN_OR_RETURN(Functions of_report, Read(lines, "proven "));
    for (auto &[symbol, facts] : of_report) {
      auto [at, is_new] = proven.try_emplace(symbol, facts);
      if (is_new || at->second == facts) continue;
      return InvalidArgumentErrorBuilder()
             << "two reports say different things of " << symbol;
    }
  }
  return Library(std::move(all), std::move(proven), std::move(claimed))
      .Report();
}

}  // namespace bedrock
