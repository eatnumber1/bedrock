// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/stand_ins.h"

#include <iterator>
#include <string>
#include <string_view>

#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "re2/re2.h"

namespace bedrock {

namespace {

// The variable StandInFor<...>::kNames, by its mangled name. It has the
// function in an array of one. The pointer to a member is two numbers: its
// address, and 0. One that is virtual has no address.
const RE2 &NamesLine() {
  static const absl::NoDestructor<RE2> kNames(
      R"re((?m)^@"?_ZN7bedrock10StandInForI.*E6kNamesE"? = .*\[(?:\{ i64, i64 \} \{ i64 ptrtoint \()?ptr (@"[^"]+"|@[\w.$-]+)(?: to i64\), i64 0 \})?\] \}, ptr (@"[^"]+"|@[\w.$-]+) \}.*\n)re");
  return *kNames;
}

// Each function that `module` has a stand-in for, and the stand-in.
absl::StatusOr<absl::btree_map<std::string_view, std::string_view>> StandInsOf(
    std::string_view module) {
  static const absl::NoDestructor<RE2> kAnyNames(
      R"re((?m)^@"?_ZN7bedrock10StandInForI.*E6kNamesE"? = )re");
  absl::btree_map<std::string_view, std::string_view> stand_ins;
  std::string_view real;
  std::string_view stand_in;
  for (std::string_view left = module;
       RE2::FindAndConsume(&left, NamesLine(), &real, &stand_in);) {
    stand_ins[real] = stand_in;
  }
  int named = 0;
  for (std::string_view left = module;
       RE2::FindAndConsume(&left, *kAnyNames);) {
    ++named;
  }
  if (named != std::ssize(stand_ins)) {
    return InvalidArgumentErrorBuilder()
           << named << " StandInFor, of which " << stand_ins.size()
           << " name another function each and its stand-in";
  }
  return stand_ins;
}

// The names of those of `stand_ins` that `may_be_unused` does not allow to be.
absl::btree_set<std::string_view> ThatMustBeUsed(
    const absl::btree_map<std::string_view, std::string_view> &stand_ins,
    MayBeUnused may_be_unused) {
  absl::btree_set<std::string_view> names;
  if (may_be_unused == MayBeUnused::kAny) return names;
  for (const auto &[name, other] : stand_ins) {
    // The name of a function of C++ is mangled, and that of one of C is not.
    bool is_of_c = !absl::StrContains(name, "_Z");
    if (is_of_c && may_be_unused == MayBeUnused::kThoseOfTheCLibrary) continue;
    names.insert(name);
  }
  return names;
}

}  // namespace

absl::StatusOr<absl::btree_map<std::string, std::string>> StandInsIn(
    std::string_view module) {
  ASSIGN_OR_RETURN(auto stand_ins, StandInsOf(module));
  absl::btree_map<std::string, std::string> symbols;
  auto symbol_of = [](std::string_view name) {
    return std::string(
        absl::StripSuffix(absl::StripPrefix(name.substr(1), "\""), "\""));
  };
  for (const auto &[name, other] : stand_ins) {
    symbols[symbol_of(name)] = symbol_of(other);
  }
  return symbols;
}

absl::StatusOr<absl::btree_set<std::string>> FunctionsWithStandIn(
    std::string_view module) {
  ASSIGN_OR_RETURN(auto stand_ins, StandInsOf(module));
  absl::btree_set<std::string> functions;
  for (const auto &[name, other] : stand_ins) {
    functions.emplace(absl::StripPrefix(name, "@"));
  }
  return functions;
}

absl::StatusOr<std::string> UseStandIns(std::string_view module,
                                        MayBeUnused may_be_unused) {
  static const absl::NoDestructor<RE2> kSymbol(R"re((@"[^"]+"|@[\w.$-]+))re");
  ASSIGN_OR_RETURN(auto stand_ins, StandInsOf(module));
  if (stand_ins.empty()) return std::string(module);

  std::string changed;
  absl::btree_set<std::string_view> unused =
      ThatMustBeUsed(stand_ins, may_be_unused);
  for (std::string_view line : absl::StrSplit(module, '\n')) {
    std::string whole = absl::StrCat(line, "\n");
    if (RE2::FullMatch(whole, NamesLine())) continue;
    // The function's own name, before its parameters.
    bool names_itself =
        absl::StartsWith(line, "define ") || absl::StartsWith(line, "declare ");
    std::string_view rest = line;
    std::string_view symbol;
    while (RE2::FindAndConsume(&rest, *kSymbol, &symbol)) {
      auto found = stand_ins.find(symbol);
      absl::StrAppend(
          &changed, line.substr(0, line.size() - rest.size() - symbol.size()));
      if (found == stand_ins.end() || names_itself) {
        absl::StrAppend(&changed, symbol);
      } else {
        absl::StrAppend(&changed, found->second);
        unused.erase(symbol);
      }
      names_itself = false;
      line = rest;
    }
    absl::StrAppend(&changed, line, "\n");
  }
  if (!unused.empty()) {
    return InvalidArgumentErrorBuilder()
           << "a stand-in for what the proof does not use: "
           << absl::StrJoin(unused, " ");
  }
  changed.pop_back();  // The text ended in a line's end already.
  return changed;
}

}  // namespace bedrock
