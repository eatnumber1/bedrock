// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/banned_symbols/banned_symbols.h"

#include <cstddef>
#include <iterator>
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
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "bedrock/testonly/glob_match.h"
#include "re2/re2.h"
#include "weakens/command_runner.h"

namespace bedrock {
namespace {

// The origin of a symbol that no scanned object references.
constexpr std::string_view kRuntime = "<runtime>";

std::string Fix(const DenyList &list) {
  return absl::StrCat(
      "fix: remove it from our code; a use that does not break the rule (a "
      "syscalls wrapper, startup-only code, a test-only wrapper, a "
      "third-party library) takes an allow line in ",
      list.file,
      " saying why, with a `Grows:` trailer "
      "(docs/rules/process/test-weakening.md); a crash symbol in our own code "
      "needs russ's approval");
}

// The names that refer to a symbol, by symbol.
using Referrers = absl::btree_map<std::string, absl::btree_set<std::string>>;

// Adds the line of `words`, the text before its bar, to `list`.
bool AddLine(const std::vector<std::string> &words, std::string_view why,
             DenyList &list) {
  constexpr size_t kPair = 2;     // `ban SYMBOL` has two words.
  constexpr size_t kTriple = 3;   // `allow ORIGIN SYMBOL` has three words.
  constexpr size_t kWithVia = 5;  // `via FUNCTION` adds two words.
  const std::string &kind = words.front();
  if (kind == "ban" && words.size() == kPair) {
    list.bans.push_back({.symbol = words[1], .rule = std::string(why)});
    return true;
  }
  if (kind == "input" && words.size() == kTriple) {
    list.inputs.push_back({.input_class = words[1], .path = words[2]});
    return true;
  }
  bool has_via = words.size() == kWithVia && words[kTriple] == "via";
  if (kind != "allow" || (words.size() != kTriple && !has_via)) return false;
  AllowLine &line = list.allows.emplace_back();
  line.origin = words[1];
  line.symbol = words[2];
  if (has_via) line.via = words.back();
  line.reason = why;
  return true;
}

absl::StatusOr<std::string> Output(groundrules::CommandRunner &runner,
                                   const std::vector<std::string> &argv) {
  ASSIGN_OR_RETURN(groundrules::CommandResult result, runner.Run(argv));
  if (result.exit_code == 0) return std::move(result.output);
  return InternalErrorBuilder()
         << argv.front() << ": exit " << result.exit_code << "\n"
         << result.output;
}

// The types of a strong definition, and of a weak one: what a header defines is
// weak in each object that uses it.
constexpr std::string_view kStrong = "TDBR";
constexpr std::string_view kWeak = "VW";

// The names that `nm` lists with `option` for the file at `path`, without
// their version; with `types`, only those of one of these.
absl::StatusOr<absl::btree_set<std::string>> Names(
    groundrules::CommandRunner &runner, std::string_view nm,
    std::string_view option, std::string_view path, std::string_view types) {
  // nm -P: a name, its type and, for a definition, where it is.
  static const absl::NoDestructor<RE2> kLine(R"((\S+) (\S)(?: .*)?)");
  ASSIGN_OR_RETURN(std::string output,
                   Output(runner, {std::string(nm), "-P", std::string(option),
                                   std::string(path)}));
  absl::btree_set<std::string> names;
  std::string_view name;
  std::string_view type;
  for (std::string_view line : absl::StrSplit(output, '\n')) {
    if (!RE2::FullMatch(line, *kLine, &name, &type)) continue;
    if (!types.empty() && !absl::StrContains(types, type)) continue;
    names.emplace(name.substr(0, name.find('@')));
  }
  return names;
}

// The symbol that a relocation line of llvm-objdump names (without its addend:
// no symbol has a + or a -), or empty.
std::string RelocatedSymbol(std::string_view line) {
  static const absl::NoDestructor<RE2> kRelocation(R"(\sR_\w+\s+([^\s+-]+))");
  std::string symbol;
  RE2::PartialMatch(line, *kRelocation, &symbol);
  return symbol;
}

// The functions whose code has a relocation against each symbol.
absl::StatusOr<Referrers> CodeReferrers(groundrules::CommandRunner &runner,
                                        const std::string &objdump,
                                        const std::string &path) {
  static const absl::NoDestructor<RE2> kFunction(R"([0-9a-f]+ <([^>]+)>:)");
  ASSIGN_OR_RETURN(
      std::string output,
      Output(runner, {objdump, "-dr", "--no-show-raw-insn", path}));
  Referrers referrers;
  std::string function;
  for (std::string_view line : absl::StrSplit(output, '\n')) {
    if (RE2::FullMatch(line, *kFunction, &function)) continue;
    std::string symbol = RelocatedSymbol(line);
    if (!symbol.empty()) referrers[symbol].insert(function);
  }
  return referrers;
}

// The sections other than code with a relocation against each symbol: a
// pointer to a function in data.
absl::StatusOr<Referrers> DataReferrers(groundrules::CommandRunner &runner,
                                        const std::string &objdump,
                                        const std::string &path) {
  static const absl::NoDestructor<RE2> kSection(
      R"(RELOCATION RECORDS FOR \[([^\]]+)\]:)");
  ASSIGN_OR_RETURN(std::string output, Output(runner, {objdump, "-r", path}));
  Referrers referrers;
  std::string section;
  for (std::string_view line : absl::StrSplit(output, '\n')) {
    if (RE2::FullMatch(line, *kSection, &section)) continue;
    std::string symbol = RelocatedSymbol(line);
    if (symbol.empty() || section.starts_with(".text")) continue;
    referrers[symbol].insert(section);
  }
  return referrers;
}

class Checker {
 public:
  Checker(groundrules::CommandRunner &runner, const ObjectTools &tools,
          const DenyList &list)
      : runner_(runner), tools_(tools), list_(list) {}

  absl::Status CheckObject(const std::string &path) {
    ASSIGN_OR_RETURN(absl::btree_set<std::string> referenced,
                     Names(runner_, tools_.nm, "--undefined-only", path, ""));
    ASSIGN_OR_RETURN(absl::btree_set<std::string> inlined,
                     Names(runner_, tools_.nm, "--defined-only", path, kWeak));
    referenced.merge(inlined);
    std::string_view origin = OriginOf(path);
    object_ = path;
    code_.clear();
    data_.clear();
    read_ = false;
    for (const std::string &symbol : referenced) {
      const BanLine *ban = BanOf(symbol);
      if (ban == nullptr) continue;
      referenced_.insert(symbol);
      ASSIGN_OR_RETURN(std::vector<std::string> places,
                       Uncovered(origin, symbol));
      for (std::string_view place : places) {
        report_.problems.push_back(
            absl::StrCat("banned symbol ", symbol, " referenced by ", origin,
                         place, ": ", ban->rule, "; ", Fix(list_)));
      }
    }
    return absl::OkStatus();
  }

  // Judges what the binary defines, after its objects.
  absl::Status CheckBinary(std::string_view path) {
    ASSIGN_OR_RETURN(absl::btree_set<std::string> defined,
                     Names(runner_, tools_.nm, "--defined-only", path, ""));
    for (const std::string &symbol : defined) {
      const BanLine *ban = BanOf(symbol);
      if (ban == nullptr || referenced_.contains(symbol)) continue;
      // No object references it, so there is no function for a `via`.
      if (UseWholeLines(Matching(kRuntime, symbol))) continue;
      report_.problems.push_back(absl::StrCat(
          "banned symbol ", symbol,
          " is in the linked binary but no scanned object references it "
          "(pulled in by the C or C++ runtime): ",
          ban->rule, "; ", Fix(list_)));
    }
    return absl::OkStatus();
  }

  SymbolReport Take() { return std::move(report_); }

 private:
  const BanLine *absl_nullable BanOf(std::string_view symbol) const {
    auto ban = absl::c_find_if(list_.bans, [&](const BanLine &line) {
      return GlobMatches(line.symbol, symbol);
    });
    return ban == list_.bans.end() ? nullptr : &*ban;
  }

  // The indices of the allow lines whose origin and symbol match.
  std::vector<size_t> Matching(std::string_view origin,
                               std::string_view symbol) const {
    std::vector<size_t> lines;
    for (size_t i = 0; i < list_.allows.size(); ++i) {
      const AllowLine &line = list_.allows[i];
      if (GlobMatches(line.origin, origin) &&
          GlobMatches(line.symbol, symbol)) {
        lines.push_back(i);
      }
    }
    return lines;
  }

  // Marks those of `lines` without a `via` as used; returns whether there are
  // any.
  bool UseWholeLines(const std::vector<size_t> &lines) {
    bool any = false;
    for (size_t i : lines) {
      if (list_.allows[i].via.has_value()) continue;
      report_.used.insert(i);
      any = true;
    }
    return any;
  }

  bool UseVia(const std::vector<size_t> &lines, std::string_view function) {
    bool any = false;
    for (size_t i : lines) {
      // UseWholeLines has taken each line without a `via`.
      if (!GlobMatches(list_.allows[i].via.value_or(""), function)) continue;
      report_.used.insert(i);
      any = true;
    }
    return any;
  }

  // Where the object references `symbol` with no line that covers it: "" for
  // the object as a whole, or " in FUNCTION" and " from data (SECTION)" where
  // only lines with a `via` match.
  absl::StatusOr<std::vector<std::string>> Uncovered(
      std::string_view origin, const std::string &symbol) {
    std::vector<size_t> lines = Matching(origin, symbol);
    if (lines.empty()) return std::vector<std::string>{""};
    if (UseWholeLines(lines)) return std::vector<std::string>{};
    if (!read_) {
      ASSIGN_OR_RETURN(code_, CodeReferrers(runner_, tools_.objdump, object_));
      ASSIGN_OR_RETURN(data_, DataReferrers(runner_, tools_.objdump, object_));
      read_ = true;
    }
    std::vector<std::string> places;
    for (std::string_view section : data_[symbol]) {
      places.push_back(absl::StrCat(" from data (", section, ")"));
    }
    for (std::string_view function : code_[symbol]) {
      if (UseVia(lines, function)) continue;
      places.push_back(absl::StrCat(" in ", function));
    }
    return places;
  }

  groundrules::CommandRunner &runner_;
  const ObjectTools &tools_;
  const DenyList &list_;
  absl::btree_set<std::string> referenced_;
  SymbolReport report_;
  // The object being judged, and, once `read_`, who refers to what in it.
  std::string object_;
  bool read_ = false;
  Referrers code_;
  Referrers data_;
};

}  // namespace

absl::StatusOr<DenyList> ParseDenyList(std::string_view file,
                                       std::string_view text) {
  DenyList list = {.file = std::string(file)};
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    line = absl::StripAsciiWhitespace(line.substr(0, line.find('#')));
    if (line.empty()) continue;
    std::pair<std::string_view, std::string_view> parts =
        absl::StrSplit(line, absl::MaxSplits('|', 1));
    std::string_view why = absl::StripAsciiWhitespace(parts.second);
    std::vector<std::string> words =
        absl::StrSplit(parts.first, ' ', absl::SkipWhitespace());
    if (why.empty() || words.empty() || !AddLine(words, why, list)) {
      return InvalidArgumentErrorBuilder()
             << file
             << ": not `ban GLOB | rule`, `allow ORIGIN GLOB [via FUNCTION] | "
                "reason` or `input CLASS PATH | reason`: "
             << line;
    }
  }
  return list;
}

void AddSharedList(DenyList shared, DenyList &list) {
  for (AllowLine &line : shared.allows) line.shared = true;
  for (InputLine &line : shared.inputs) line.shared = true;
  absl::c_move(shared.bans, std::back_inserter(list.bans));
  absl::c_move(shared.allows, std::back_inserter(list.allows));
  absl::c_move(shared.inputs, std::back_inserter(list.inputs));
}

std::string_view OriginOf(std::string_view path) {
  absl::ConsumePrefix(&path, "external/");
  absl::ConsumePrefix(&path, "../");
  return path;
}

absl::StatusOr<SymbolReport> CheckBannedSymbols(
    groundrules::CommandRunner &runner, const ObjectTools &tools,
    std::string_view binary, std::span<const std::string> objects,
    const DenyList &list) {
  Checker checker(runner, tools, list);
  for (const std::string &object : objects) {
    RETURN_IF_ERROR(checker.CheckObject(object));
  }
  RETURN_IF_ERROR(checker.CheckBinary(binary));
  return checker.Take();
}

absl::StatusOr<std::vector<std::string>> UnscannedInputs(
    groundrules::CommandRunner &runner, const ObjectTools &tools,
    std::string_view binary, std::span<const std::string> archives) {
  static const absl::NoDestructor<RE2> kNeeded(
      R"((?s)NeededLibraries \[\n(.*?)\])");
  ASSIGN_OR_RETURN(absl::btree_set<std::string> linked,
                   Names(runner, tools.nm, "--defined-only", binary, kStrong));
  std::vector<std::string> inputs;
  for (std::string_view archive : archives) {
    ASSIGN_OR_RETURN(
        absl::btree_set<std::string> names,
        Names(runner, tools.nm, "--defined-only", archive, kStrong));
    if (absl::c_any_of(names, [&](std::string_view name) {
          return linked.contains(name);
        })) {
      inputs.emplace_back(OriginOf(archive));
    }
  }
  ASSIGN_OR_RETURN(
      std::string output,
      Output(runner, {tools.readobj, "--needed-libs", std::string(binary)}));
  std::string_view needed;
  RE2::PartialMatch(output, *kNeeded, &needed);
  for (std::string_view soname :
       absl::StrSplit(needed, '\n', absl::SkipWhitespace())) {
    inputs.push_back(
        absl::StrCat("needed:", absl::StripAsciiWhitespace(soname)));
  }
  return inputs;
}

std::vector<std::string> InputProblems(std::span<const std::string> inputs,
                                       const DenyList &list) {
  std::vector<std::string> problems;
  for (const std::string &input : inputs) {
    if (absl::c_any_of(list.inputs, [&](const InputLine &line) {
          return GlobMatches(line.path, input);
        })) {
      continue;
    }
    problems.push_back(absl::StrCat(
        input,
        " is linked and in no class; fix: add an `input CLASS GLOB` line to ",
        list.file, ", with the class that russ approved"));
  }
  for (const InputLine &line : list.inputs) {
    if (line.shared || absl::c_any_of(inputs, [&](std::string_view input) {
          return GlobMatches(line.path, input);
        })) {
      continue;
    }
    problems.push_back(absl::StrCat("input line ", line.path,
                                    " matches nothing that is linked; fix: "
                                    "delete it"));
  }
  return problems;
}

}  // namespace bedrock
