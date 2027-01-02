// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/proof/guarantee_list.h"
#include "bedrock/status.h"
#include "re2/re2.h"

namespace bedrock {

absl::btree_set<std::string> FunctionsDefinedIn(std::string_view module) {
  // What comes before the name is how it is linked, what it returns and
  // attributes. A name with other characters is in quotes.
  static const absl::NoDestructor<RE2> kDefinition(
      R"re((?m)^define ([^@\n]*)@("[^"]+"|[\w.$-]+)\()re");
  static const absl::NoDestructor<RE2> kNotAlone(
      R"re(^(private|internal|available_externally|linkonce|weak)(_odr)? )re");
  absl::btree_set<std::string> functions;
  std::string_view before;
  std::string_view name;
  while (RE2::FindAndConsume(&module, *kDefinition, &before, &name)) {
    if (!RE2::PartialMatch(before, *kNotAlone)) functions.emplace(name);
  }
  return functions;
}

namespace {

// What the text of a module names.
struct Names {
  // By function or variable.
  absl::btree_map<std::string_view, absl::btree_set<std::string_view>> named_by;
  absl::btree_set<std::string_view> functions;
  // Those that GlobalsReachedFrom tells of.
  absl::btree_set<std::string_view> variables;
};

// Whether `line` is of a variable that is not constant, and not one of those
// that are taken to do no harm. What C, or C++ outside a namespace, calls
// `name` has no `_Z`, so those of the C library and of the stubs are left out
// each by its own name: one of ours may be called anything else.
bool IsOfAVariable(std::string_view line) {
  // What is before the type is how it is linked.
  static const absl::NoDestructor<RE2> kVariable(
      R"re(^@("[^"]+"|[\w.$-]+) = (?:[^@{\["]*\b)?global )re");
  static const absl::NoDestructor<RE2> kLeftOut(
      R"re(^(_Z[A-Z]*(St|4absl|10__cxxabiv)|)re"
      R"re((stdin|stdout|stderr|environ|proof_memchr_memo)$))re");
  std::string_view symbol;
  return RE2::PartialMatch(line, *kVariable, &symbol) &&
         !RE2::PartialMatch(symbol, *kLeftOut);
}

Names NamesIn(std::string_view module) {
  static const absl::NoDestructor<RE2> kSymbol(R"re(@("[^"]+"|[\w.$-]+))re");
  Names names;
  std::string_view of;
  for (std::string_view line : absl::StrSplit(module, '\n')) {
    std::string_view rest = line;
    bool is_function = absl::StartsWith(line, "define ");
    if (is_function || absl::StartsWith(line, "@")) {
      RE2::FindAndConsume(&rest, *kSymbol, &of);
    } else if (!absl::StartsWith(line, " ")) {
      continue;
    }
    if (is_function) names.functions.insert(of);
    if (IsOfAVariable(line)) names.variables.insert(of);
    std::string_view symbol;
    while (RE2::FindAndConsume(&rest, *kSymbol, &symbol)) {
      names.named_by[of].insert(symbol);
    }
  }
  return names;
}

}  // namespace

absl::StatusOr<absl::btree_set<std::string>> GlobalsReachedFrom(
    std::string_view entry, std::string_view module) {
  Names names = NamesIn(module);
  if (!names.functions.contains(entry)) {
    return NotFoundErrorBuilder() << "the module does not define " << entry;
  }
  std::vector<std::string_view> left = {entry};
  absl::btree_set<std::string_view> reached = {entry};
  absl::btree_set<std::string> globals;
  while (!left.empty()) {
    std::string_view symbol = left.back();
    left.pop_back();
    if (names.variables.contains(symbol)) globals.emplace(symbol);
    for (std::string_view next : names.named_by[symbol]) {
      if (reached.insert(next).second) left.push_back(next);
    }
  }
  return globals;
}

std::string GuaranteeList(const Guarantees &guarantees) {
  std::string list;
  for (const std::string &function : guarantees.guaranteed) {
    absl::StrAppend(&list, "proved ", function, "\n");
  }
  for (const std::string &function : guarantees.defined) {
    if (guarantees.guaranteed.contains(function)) continue;
    absl::StrAppend(&list, "no guarantee ", function, "\n");
  }
  for (const std::string &variable : guarantees.globals) {
    absl::StrAppend(&list, "global ", variable, "\n");
  }
  return list;
}

}  // namespace bedrock
