// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/stable_names.h"

#include <cstddef>
#include <string>
#include <string_view>

#include "absl/base/no_destructor.h"
#include "absl/container/flat_hash_map.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

// Whether a name after `%` is a type's. A local value has another form where
// its label stands, so locals keep theirs.
bool IsType(std::string_view name) {
  return absl::StartsWith(name, "struct.") ||
         absl::StartsWith(name, "class.") || absl::StartsWith(name, "union.");
}

// What stands before the new number of a name. Empty: the name stays.
std::string_view BaseOf(std::string_view sigil, std::string_view name) {
  static const absl::NoDestructor<RE2> kNumbered(R"((.+?)(?:\.[0-9]+)+)");
  if (sigil == "%") return IsType(name) ? "struct" : "";
  if (absl::StartsWith(name, "llvm.")) return "";
  std::string_view base;
  return RE2::FullMatch(name, *kNumbered, &base) ? base : "";
}

}  // namespace

std::string NumberNamesInOrder(std::string_view module) {
  // A name, with or without quotes, or a string, in which nothing is a name.
  static const absl::NoDestructor<RE2> kName(
      R"re(([@$%])(?:"([^"]*)"|([-A-Za-z$._][-A-Za-z0-9$._]*))|"[^"]*")re");
  // The new names. A comdat's name is that of a global.
  absl::flat_hash_map<std::string, std::string> renamed;
  absl::flat_hash_map<std::string, int> count;
  std::string made;
  made.reserve(module.size());
  std::string_view rest = module;
  std::string_view sigil;
  std::string_view quoted;
  std::string_view plain;
  size_t copied = 0;
  while (RE2::FindAndConsume(&rest, *kName, &sigil, &quoted, &plain)) {
    std::string_view name = quoted.empty() ? plain : quoted;
    std::string_view base = BaseOf(sigil, name);
    if (base.empty()) continue;
    std::string_view space = sigil == "%" ? "%" : "@";
    auto [it, is_new] = renamed.try_emplace(absl::StrCat(space, name));
    if (is_new) {
      it->second = absl::StrCat(base, ".", ++count[absl::StrCat(space, base)]);
    }
    // Of a name in quotes, the match has one more character, the last.
    size_t end = module.size() - rest.size() - (quoted.empty() ? 0 : 1);
    size_t start = end - name.size();
    absl::StrAppend(&made, module.substr(copied, start - copied), it->second);
    copied = end;
  }
  absl::StrAppend(&made, module.substr(copied));
  return made;
}

}  // namespace bedrock
