// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/spec.h"

#include <cxxabi.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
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
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/stand_ins.h"
#include "bedrock/status.h"
#include "re2/re2.h"

namespace bedrock {

namespace {

using Words = std::span<const std::string>;

// Spaces inside a parameter list belong to its name. Quotes also allow
// spaces in a template argument, an operator name or a trailing qualifier.
absl::StatusOr<std::vector<std::string>> SpecWords(std::string_view line) {
  std::vector<std::string> words;
  while (!(line = absl::StripLeadingAsciiWhitespace(line)).empty()) {
    if (line.starts_with('#')) break;
    if (absl::ConsumePrefix(&line, "\"")) {
      size_t end = line.find('"');
      if (end == std::string_view::npos) {
        return InvalidArgumentErrorBuilder() << "an unclosed quoted name";
      }
      words.emplace_back(line.substr(0, end));
      line.remove_prefix(end + 1);
      continue;
    }
    size_t end = 0;
    int depth = 0;
    for (; end < line.size() && line[end] != '#'; ++end) {
      char c = line[end];
      if (depth == 0 && absl::ascii_isspace(static_cast<unsigned char>(c))) {
        break;
      }
      depth += static_cast<int>(c == '(') - static_cast<int>(c == ')');
    }
    words.emplace_back(line.substr(0, end));
    line.remove_prefix(end);
  }
  return words;
}

struct Free {
  void operator()(void *absl_nullable memory) const { std::free(memory); }
};

// The inline namespaces and the ABI tags.
void StripVersions(std::string &name) {
  static const absl::NoDestructor<RE2> kVersions(
      R"(\b(?:__1|lts_[0-9]{8})::|\[abi:[^\]]+\])");
  RE2::GlobalReplace(&name, *kVersions, "");
}

// Drop the result that the demangler writes before a function template.
// A space inside a template or an unnamed namespace is part of the name.
std::string_view WithoutResult(std::string_view name) {
  size_t start = 0;
  int angles = 0;
  for (size_t i = 0; i < name.size(); ++i) {
    if (angles == 0 && name.substr(i).starts_with("operator")) break;
    if (name.substr(i).starts_with("(anonymous namespace)")) {
      i += std::string_view("(anonymous namespace)").size() - 1;
      continue;
    }
    char c = name[i];
    if (angles == 0 && c == '(') break;
    if (angles == 0 && c == ' ') start = i + 1;
    angles += static_cast<int>(c == '<') - static_cast<int>(c == '>');
  }
  return name.substr(start);
}

bool TakeGroup(std::string_view &text, char open, char close) {
  if (text.empty() || text.front() != open) return false;
  int depth = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    depth += static_cast<int>(text[i] == open);
    depth -= static_cast<int>(text[i] == close);
    if (depth == 0) {
      text.remove_prefix(i + 1);
      return true;
    }
  }
  return false;
}

bool Matches(std::string_view name, std::string_view signature) {
  if (name == signature) return true;
  if (!absl::ConsumeSuffix(&name, "(...)") && absl::StrContains(name, '(')) {
    return false;
  }
  if (!absl::ConsumePrefix(&signature, name)) return false;
  static const absl::NoDestructor<RE2> kTail(
      R"((?: (?:const|volatile|&&|&))*(?: \[clone [^\]]+\]| \(\.[^()]+\))?)");
  if (signature.starts_with('<') && !TakeGroup(signature, '<', '>')) {
    return false;
  }
  // A scope after a group is part of another name, even if that scope was
  // made by a function with the requested name.
  return TakeGroup(signature, '(', ')') && RE2::FullMatch(signature, *kTail);
}

// What `symbol` is in C++, as CxxName says, or nothing if it is none.
std::optional<std::string> SignatureOf(const std::string &symbol) {
  if (!symbol.starts_with("_Z")) return std::nullopt;
  std::unique_ptr<char, Free> text(
      abi::__cxa_demangle(symbol.c_str(), nullptr, nullptr, nullptr));
  if (text == nullptr) return std::nullopt;
  std::string name(text.get());
  StripVersions(name);
  // "non-virtual thunk to F()" and its like are not F: they stay whole.
  if (symbol.starts_with("_ZT")) return name;
  return std::string(WithoutResult(name));
}

class Symbols {
 public:
  explicit Symbols(std::string_view program) : program_(program) {}

  absl::Status Resolve(std::string &name,
                       Symbols *absl_nullable other = nullptr) {
    if (!absl::StrContains(name, "::") &&
        name.find_first_of("(<") == std::string::npos) {
      return absl::OkStatus();  // An LLVM symbol.
    }
    std::string plain = name;
    absl::RemoveExtraAsciiWhitespace(&plain);
    StripVersions(plain);
    absl::btree_map<std::string, std::string> matches;
    Find(plain, matches);
    if (matches.empty() && other != nullptr) other->Find(plain, matches);
    if (matches.size() == 1) {
      name = matches.begin()->first;
      return absl::OkStatus();
    }
    if (matches.empty()) {
      return InvalidArgumentErrorBuilder() << "no function " << name;
    }
    auto error = InvalidArgumentErrorBuilder();
    error << "ambiguous function " << name << ":";
    for (const auto &[symbol, signature] : matches) {
      error << "\n  " << signature << " (" << symbol << ")";
    }
    return std::move(error);
  }

 private:
  void Find(std::string_view name,
            absl::btree_map<std::string, std::string> &matches) {
    if (!names_.has_value()) names_ = ReadNames();
    for (const auto &[symbol, signature] : *names_) {
      if (Matches(name, signature)) matches.emplace(symbol, signature);
    }
  }

  std::vector<std::pair<std::string, std::string>> ReadNames() const {
    std::vector<std::pair<std::string, std::string>> names;
    for (std::string &symbol : FunctionSymbols(program_)) {
      std::optional<std::string> name = SignatureOf(symbol);
      if (!name.has_value()) continue;
      names.emplace_back(std::move(symbol), *std::move(name));
    }
    return names;
  }

  std::string_view program_;
  std::optional<std::vector<std::pair<std::string, std::string>>> names_;
};

absl::Status ResolveNames(std::span<std::string> names, Symbols &before,
                          Symbols *absl_nullable now = nullptr) {
  for (std::string &name : names) RETURN_IF_ERROR(before.Resolve(name, now));
  return absl::OkStatus();
}

// Of a line that has the name of a right first, and then a function.
absl::Status ResolveRightLine(std::span<std::string> words, Symbols &before) {
  if (words.size() > 2) RETURN_IF_ERROR(before.Resolve(words[2]));
  // The predicate after `unless`.
  return words[0] == "passes" ? before.Resolve(words.back()) : absl::OkStatus();
}

// What a line begins with that names no function.
constexpr std::array<std::string_view, 6> kOfNoFunction = {
    "field", "new_member", "allocator", "releaser", "assembly", "right"};

// What a line begins with that has the name of a right, and then a function.
constexpr std::array<std::string_view, 4> kOfARight = {"makes", "uses", "needs",
                                                       "passes"};

absl::Status ResolveLine(std::vector<std::string> &words, Symbols &before,
                         Symbols *absl_nullable now) {
  std::string_view kind = words[0];
  if (absl::c_linear_search(kOfNoFunction, kind)) return absl::OkStatus();
  // source: the first three words are `stores STRUCT MEMBER`.
  constexpr size_t kWhoStores = 3;
  if (kind == "stores" || kind == "keeps") {
    return ResolveNames(
        std::span(words).subspan(std::min(words.size(), kWhoStores)), before);
  }
  if (absl::c_linear_search(kOfARight, kind)) {
    return ResolveRightLine(words, before);
  }
  RETURN_IF_ERROR(before.Resolve(words[1], kind == "renamed" ? nullptr : now));
  if (kind == "renamed" && words.size() > 2) {
    return (now == nullptr ? before : *now).Resolve(words[2]);
  }
  // source: the first three words are `inline F in`.
  constexpr size_t kCaller = 3;
  if (kind == "inline" && words.size() > kCaller && words[2] == "in") {
    return ResolveNames(std::span(words).subspan(kCaller), before, now);
  }
  if (kind == "trusted" || kind == "owed") {
    return ResolveNames(std::span(words).subspan(2), before);
  }
  if ((kind == "requires" || kind == "holds" || kind == "ends" ||
       kind == "follows" || kind == "of") &&
      words.size() > 2) {
    return before.Resolve(words[2]);
  }
  return absl::OkStatus();
}

absl::StatusOr<uint64_t> Number(std::string_view word) {
  int64_t negative = 0;
  uint64_t number = 0;
  if (absl::SimpleAtoi(word, &number)) return number;
  if (absl::SimpleAtoi(word, &negative)) return static_cast<uint64_t>(negative);
  return InvalidArgumentErrorBuilder() << "no number: " << word;
}

absl::StatusOr<std::vector<uint64_t>> Numbers(Words words) {
  std::vector<uint64_t> numbers;
  numbers.reserve(words.size());
  for (const std::string &word : words) {
    ASSIGN_OR_RETURN(uint64_t number, Number(word));
    numbers.push_back(number);
  }
  return numbers;
}

// `how` is what follows the member of the field.
absl::StatusOr<Field> ParseField(const std::string &type,
                                 std::string_view member, Words how) {
  ASSIGN_OR_RETURN(size_t number, Number(member));
  Field field = {.type = type, .member = number};
  if (how.empty()) return field;
  const std::string &word = how[0];
  Words rest = how.subspan(1);
  if (word == "unless" && rest.size() > 1) {
    ASSIGN_OR_RETURN(field.guard, Number(rest[0]));
    ASSIGN_OR_RETURN(field.guard_values, Numbers(rest.subspan(1)));
    return field;
  }
  if (word == "range" && rest.size() == 2) {
    std::pair<int64_t, int64_t> range;
    if (!absl::SimpleAtoi(rest[0], &range.first) ||
        !absl::SimpleAtoi(rest[1], &range.second) || range.first > 0 ||
        range.second < 0) {
      return InvalidArgumentErrorBuilder() << "a range has to have 0 in it";
    }
    field.range = range;
    return field;
  }
  if (word == "extent" && rest.size() == 1) {
    ASSIGN_OR_RETURN(field.extent, Number(rest[0]));
    return field;
  }
  for (const std::string &pair : how) {
    std::pair<std::string_view, std::string_view> values =
        absl::StrSplit(pair, absl::MaxSplits(':', 1));
    ASSIGN_OR_RETURN(uint64_t before, Number(values.first));
    ASSIGN_OR_RETURN(uint64_t now, Number(values.second));
    field.values.emplace_back(before, now);
  }
  return field;
}

// `how` is empty, "same_in P" or "same_in P unless RESULT...".
absl::StatusOr<Difference> ParseDifference(const std::string &type,
                                           std::string_view member, Words how) {
  ASSIGN_OR_RETURN(size_t number, Number(member));
  Difference difference = {.type = type, .member = number};
  if (how.empty()) return difference;
  ASSIGN_OR_RETURN(difference.same_in, Number(how[1]));
  Words unless = how.subspan(2);
  if (unless.empty()) return difference;
  ASSIGN_OR_RETURN(difference.except_results, Numbers(unless.subspan(1)));
  return difference;
}

bool IsDifference(Words how) {
  if (how.empty()) return true;
  if (how.size() == 1 || how[0] != "same_in") return false;
  Words unless = how.subspan(2);
  return unless.empty() || (unless.size() > 1 && unless[0] == "unless");
}

absl::StatusOr<Case> ParseCase(Words words) {
  Case of_case;
  size_t i = 0;
  for (; i + 1 < words.size() && words[i] != "each"; i += 2) {
    ASSIGN_OR_RETURN(size_t parameter, Number(words[i]));
    ASSIGN_OR_RETURN(uint64_t value, Number(words[i + 1]));
    of_case.values.emplace_back(parameter, value);
  }
  if (i < words.size() && words[i] != "each") {
    return InvalidArgumentErrorBuilder() << "a case without a value";
  }
  for (++i; i < words.size(); ++i) of_case.each.push_back(words[i]);
  return of_case;
}

bool ParseEntry(std::string_view kind, const std::string &name, Words rest,
                Spec &spec) {
  if (kind == "of" && rest.size() == 1) {
    spec.of[name].insert(rest[0]);
    return true;
  }
  if ((kind != "entry" && kind != "true") || !rest.empty()) return false;
  spec.entries.push_back(name);
  if (kind == "true") spec.proved.push_back(name);
  return true;
}

// What is followed into, by all or only by some.
bool ParseInline(std::string_view kind, const std::string &name, Words rest,
                 Spec &spec) {
  if (kind != "inline") return false;
  if (rest.empty()) {
    spec.inlined[name] = {};
    return true;
  }
  if (rest.size() == 1 || rest[0] != "in") return false;
  Words callers = rest.subspan(1);
  spec.inlined[name].insert(callers.begin(), callers.end());
  return true;
}

// Where a proof stops: at a call of `name`, which is not followed.
bool ParseStop(std::string_view kind, const std::string &name, Words rest,
               Spec &spec) {
  if (kind == "trusted" || kind == "owed") {
    auto [said, is_first] = spec.trusted.try_emplace(name);
    if (!is_first && spec.owed.contains(name) != (kind == "owed")) return false;
    if (kind == "owed") spec.owed.insert(name);
    auto &predicates = said->second;
    predicates.insert(predicates.end(), rest.begin(), rest.end());
    return true;
  }
  if (kind == "never" && rest.empty()) {
    // No call of it is as its cases say, and none is followed.
    spec.never.insert(name);
    spec.cases.try_emplace(name);
    spec.trusted.try_emplace(name);
    return true;
  }
  return false;
}

// What a call takes for granted, or what is taken for granted after it.
bool ParsePromise(std::string_view kind, const std::string &name, Words rest,
                  Spec &spec) {
  if (kind == "requires" && rest.size() == 1) {
    spec.required[name].push_back(rest[0]);
    return true;
  }
  if (kind == "stand_in" &&
      (rest.empty() || (rest.size() == 2 && rest[0] == "of"))) {
    spec.stand_ins[name] = rest.empty() ? "" : rest[1];
    return true;
  }
  // Those that say no more than a name.
  static constexpr std::array kOfAName = {
      std::pair(std::string_view("assembly"), &Spec::assembly),
      std::pair(std::string_view("frees_none"), &Spec::frees_none),
      std::pair(std::string_view("from_entry"), &Spec::from_entry),
      std::pair(std::string_view("sets"), &Spec::sets)};
  const auto *found = absl::c_find_if(
      kOfAName, [&](const auto &entry) { return entry.first == kind; });
  if (found == kOfAName.end() || !rest.empty()) return false;
  (spec.*found->second).insert(name);
  return true;
}

// What is so at each turn of a loop.
bool ParseTurns(std::string_view kind, const std::string &name, Words rest,
                Spec &spec) {
  static constexpr std::array kKinds = {
      std::pair(std::string_view("holds"), &Spec::held),
      std::pair(std::string_view("follows"), &Spec::following),
      std::pair(std::string_view("ends"), &Spec::ending)};
  const auto *found = absl::c_find_if(
      kKinds, [&](const auto &entry) { return entry.first == kind; });
  if (found == kKinds.end() || rest.size() < 2) return false;
  for (const std::string &block : rest.subspan(1)) {
    (spec.*found->second)[{name, block}].push_back(rest[0]);
  }
  return true;
}

// The blocks that are no places.
bool ParseApart(std::string_view kind, const std::string &name, Words rest,
                Spec &spec) {
  if (kind != "apart" || rest.empty()) return false;
  for (const std::string &block : rest) spec.apart.emplace(name, block);
  return true;
}

using Only = absl::btree_map<std::string, Parameters>;

// Where a line `kind` belongs that names parameters, or `none`.
Only *absl_nullable OnlyOf(std::string_view kind, bool none, Spec &spec) {
  if (kind == (none ? "changes_nothing" : "changes_only")) {
    return &spec.changes_only;
  }
  return kind == (none ? "keeps_none" : "keeps_only") ? &spec.keeps_only
                                                      : nullptr;
}

// `P`, or `P:N` of N bytes, which only `changes_only` may have.
absl::StatusOr<std::pair<size_t, std::optional<uint64_t>>> ParseNamed(
    std::string_view kind, std::string_view word) {
  if (kind != "changes_only" || !absl::StrContains(word, ':')) {
    ASSIGN_OR_RETURN(size_t parameter, Number(word));
    return std::pair(parameter, std::nullopt);
  }
  std::pair<std::string_view, std::string_view> parts =
      absl::StrSplit(word, absl::MaxSplits(':', 1));
  ASSIGN_OR_RETURN(size_t parameter, Number(parts.first));
  ASSIGN_OR_RETURN(uint64_t bytes, Number(parts.second));
  if (bytes == 0) {
    return InvalidArgumentErrorBuilder() << "no bytes to change: " << word;
  }
  return std::pair(parameter, bytes);
}

// Into `only`: what says of the function that it is so of these parameters, and
// of no more.
absl::Status ParseOnly(std::string_view kind, const std::string &name,
                       Words rest, Only &only) {
  // Two lines would each say that it is no more than its own.
  auto [found, is_new] = only.try_emplace(name);
  if (!is_new) {
    return InvalidArgumentErrorBuilder()
           << "two lines `" << kind << " " << name;
  }
  for (const std::string &word : rest) {
    ASSIGN_OR_RETURN(auto changed, ParseNamed(kind, word));
    if (!found->second.insert(changed).second) {
      return InvalidArgumentErrorBuilder()
             << "a parameter twice in `" << kind << " " << name;
    }
  }
  return absl::OkStatus();
}

absl::Status UnknownLine(std::string_view kind) {
  return InvalidArgumentErrorBuilder()
         << "an unknown line of the specification: " << kind;
}

// `rest` is `none iBITS VALUE`, as LLVM writes a number.
absl::StatusOr<NoneOfRight> ParseNone(Words rest) {
  constexpr size_t kWords = 3;   // source: the line above
  constexpr int kMostBits = 64;  // source: an address of x86-64
  NoneOfRight none;
  if (rest.size() != kWords || rest[0] != "none" || !rest[1].starts_with('i') ||
      !absl::SimpleAtoi(rest[1].substr(1), &none.bits) || none.bits < 1 ||
      none.bits > kMostBits) {
    return UnknownLine("right");
  }
  ASSIGN_OR_RETURN(none.value, Number(rest[2]));
  // What is above the number has to be that of its sign.
  uint64_t most = UINT64_MAX >> static_cast<unsigned>(kMostBits - none.bits);
  bool is_negative = rest[2].starts_with('-');
  bool fits = is_negative ? none.value >= ~(most >> 1U) : none.value <= most;
  if (!fits) {
    return InvalidArgumentErrorBuilder() << rest[2] << " is no " << rest[1];
  }
  none.value &= most;
  return none;
}

absl::Status ParseRight(const std::string &name, Words rest, Spec &spec) {
  bool must = !rest.empty() && rest[0] == "must";
  if (must) rest = rest.subspan(1);
  NoneOfRight none;
  if (!rest.empty()) {
    ASSIGN_OR_RETURN(none, ParseNone(rest));
  }
  if (must) spec.must_use.insert(name);
  if (spec.rights.emplace(name, none).second) return absl::OkStatus();
  return InvalidArgumentErrorBuilder() << "two lines `right " << name << "`";
}

// `rest` is the function, and its parameters that have the right `name`.
absl::Status ParseMakes(const std::string &name, Words rest, Spec &spec) {
  if (rest.empty() || rest.size() > 2) return UnknownLine("makes");
  RightLine line = {.kind = RightLine::Kind::kMakesResult, .right = name};
  if (rest.size() == 2) {
    line.kind = RightLine::Kind::kMakes;
    ASSIGN_OR_RETURN(line.parameter, Number(rest[1]));
  }
  spec.right_lines[rest[0]].push_back(std::move(line));
  return absl::OkStatus();
}

// The same of what has to have the right, where `line` says what becomes of it.
absl::Status ParseUses(RightLine line, Words rest, Spec &spec) {
  std::string_view kind =
      line.kind == RightLine::Kind::kNeeds ? "needs" : "uses";
  line.or_none = !rest.empty() && rest.back() == "or_none";
  if (line.or_none) rest = rest.first(rest.size() - 1);
  if (rest.size() < 2) return UnknownLine(kind);
  ASSIGN_OR_RETURN(std::vector<uint64_t> parameters, Numbers(rest.subspan(1)));
  for (uint64_t parameter : parameters) {
    line.parameter = parameter;
    spec.right_lines[rest[0]].push_back(line);
  }
  return absl::OkStatus();
}

// `rest` is `F P [or_none] unless PREDICATE`.
absl::Status ParsePasses(const std::string &name, Words rest, Spec &spec) {
  // source: the words of the line above without `[or_none]`.
  constexpr size_t kFewest = 4;
  bool or_none = rest.size() == kFewest + 1 && rest[2] == "or_none";
  if (rest.size() != kFewest + (or_none ? 1 : 0) ||
      rest[rest.size() - 2] != "unless") {
    return UnknownLine("passes");
  }
  ASSIGN_OR_RETURN(size_t parameter, Number(rest[1]));
  spec.right_lines[rest[0]].push_back({.kind = RightLine::Kind::kPasses,
                                       .right = name,
                                       .parameter = parameter,
                                       .or_none = or_none,
                                       .unless = rest.back()});
  return absl::OkStatus();
}

absl::Status ParseTakesNone(const std::string &name, Words rest, Spec &spec) {
  if (rest.size() != 1) return UnknownLine("takes_none");
  spec.right_lines[name].push_back(
      {.kind = RightLine::Kind::kTakesNone, .right = rest[0]});
  return absl::OkStatus();
}

// Whether the line is about what is not followed into, and has a parser of its
// own.
bool IsOfWhatIsTrusted(std::string_view kind) {
  static constexpr std::string_view kKinds[] = {
      "right", "makes", "uses", "needs", "passes", "takes_none"};
  return absl::c_linear_search(kKinds, kind);
}

absl::Status ParseWhatIsTrusted(std::string_view kind, const std::string &name,
                                Words rest, Spec &spec) {
  if (kind == "right") return ParseRight(name, rest, spec);
  if (kind == "makes") return ParseMakes(name, rest, spec);
  if (kind == "uses") {
    return ParseUses({.kind = RightLine::Kind::kUses, .right = name}, rest,
                     spec);
  }
  if (kind == "needs") {
    return ParseUses({.kind = RightLine::Kind::kNeeds, .right = name}, rest,
                     spec);
  }
  if (kind == "passes") return ParsePasses(name, rest, spec);
  return ParseTakesNone(name, rest, spec);
}

// `rest` is what follows the first two words, `kind` and `name`.
absl::Status ParseLine(std::string_view kind, const std::string &name,
                       Words rest, Spec &spec) {
  if (ParseEntry(kind, name, rest, spec) ||
      ParseInline(kind, name, rest, spec) ||
      ParseStop(kind, name, rest, spec) ||
      ParsePromise(kind, name, rest, spec) ||
      ParseTurns(kind, name, rest, spec) ||
      ParseApart(kind, name, rest, spec)) {
    return absl::OkStatus();
  }
  if (auto *only = OnlyOf(kind, rest.empty(), spec); only != nullptr) {
    return ParseOnly(kind, name, rest, *only);
  }
  if (IsOfWhatIsTrusted(kind)) {
    return ParseWhatIsTrusted(kind, name, rest, spec);
  }
  if (kind == "renamed" && rest.size() == 1) {
    spec.old_names[rest[0]] = name;
    return absl::OkStatus();
  }
  if (kind == "field" && !rest.empty()) {
    ASSIGN_OR_RETURN(Field field, ParseField(name, rest[0], rest.subspan(1)));
    spec.fields.push_back(std::move(field));
    return absl::OkStatus();
  }
  if (kind == "new_member" && rest.size() == 1) {
    ASSIGN_OR_RETURN(size_t member, Number(rest[0]));
    spec.new_members[name].push_back(member);
    return absl::OkStatus();
  }
  if (kind == "differs" && rest.size() > 1 && IsDifference(rest.subspan(2))) {
    ASSIGN_OR_RETURN(Difference difference,
                     ParseDifference(rest[0], rest[1], rest.subspan(2)));
    spec.differences[name].push_back(std::move(difference));
    return absl::OkStatus();
  }
  if (kind == "allocator" && rest.size() > 1) {
    ASSIGN_OR_RETURN(size_t member, Number(rest[0]));
    Allocator allocator = {.type = name, .member = member};
    ASSIGN_OR_RETURN(allocator.sizes, Numbers(rest.subspan(1)));
    spec.allocators.push_back(std::move(allocator));
    return absl::OkStatus();
  }
  if (kind == "releaser" && rest.size() == 1) {
    ASSIGN_OR_RETURN(size_t member, Number(rest[0]));
    spec.releasers.push_back({.type = name, .member = member});
    return absl::OkStatus();
  }
  if (kind == "case" && rest.size() > 1) {
    ASSIGN_OR_RETURN(Case of_case, ParseCase(rest));
    spec.cases[name].push_back(std::move(of_case));
    return absl::OkStatus();
  }
  return UnknownLine(kind);
}

// Two files that were linked may each have a private function of one name. The
// linker leaves it to one and puts a number behind the others, `f.3`. These are
// the others, each by the name that it had.
absl::btree_map<std::string, std::string> Renamed(std::string_view program) {
  static const absl::NoDestructor<RE2> kName(R"((.+)\.[0-9]+)");
  absl::btree_map<std::string, std::string> renamed;
  for (const std::string &symbol : FunctionSymbols(program)) {
    std::string name;
    if (RE2::FullMatch(symbol, *kName, &name)) renamed.emplace(name, symbol);
  }
  return renamed;
}

// Why `claim` can't be of `function`, or nothing if it can.
std::string WhyNotOf(const Spec &spec, const std::string &claim,
                     const std::string &function) {
  if (function == claim) return "no claim is of itself";
  if (spec.trusted.contains(function)) {
    return absl::StrCat(function, " is trusted, so no proof goes into it");
  }
  if (spec.stand_ins.contains(function)) {
    return absl::StrCat(
        function, " stands in for another, which the claim is not proven of");
  }
  return "";
}

// That each `of` line is of a claim, and of a function that a proof may go
// into.
absl::Status CheckOf(const Spec &spec,
                     std::optional<std::string_view> program) {
  absl::btree_map<std::string, std::string> renamed =
      Renamed(program.value_or(""));
  for (const auto &[claim, functions] : spec.of) {
    if (!absl::c_linear_search(spec.proved, claim)) {
      return InvalidArgumentErrorBuilder()
             << "`of " << claim << " ...`: " << claim << " has no `true` line";
    }
    for (const std::string &function : functions) {
      std::string why = WhyNotOf(spec, claim, function);
      if (auto other = renamed.find(function); other != renamed.end()) {
        why = absl::StrCat("another private function had that name, and is ",
                           other->second,
                           " now, so nobody knows which one the line is of; "
                           "fix: give one of them another name");
      }
      if (why.empty()) continue;
      return InvalidArgumentErrorBuilder()
             << "`of " << claim << " " << function << "`: " << why;
    }
  }
  return absl::OkStatus();
}

absl::StatusOr<Spec> ReadSpec(std::string_view text,
                              std::optional<std::string_view> program,
                              std::optional<std::string_view> second,
                              SpecWriter writer) {
  Spec spec;
  ASSIGN_OR_RETURN(std::vector<std::vector<std::string>> lines,
                   SpecLines(text, program, second));
  for (const std::vector<std::string> &words : lines) {
    if (writer == SpecWriter::kAuthor && words[0] == "stand_in" &&
        words.size() > 2 && words[2] == "of") {
      return InvalidArgumentErrorBuilder()
             << "`" << absl::StrJoin(words, " ")
             << "` says that a guarantee is proven, which an author can't; "
                "fix: name its guarantee_proof in the `guarantees` of the rule";
    }
    RETURN_IF_ERROR(
        ParseLine(words[0], words[1], Words(words).subspan(2), spec));
  }
  if (!spec.trusted.empty() && !spec.fields.empty()) {
    return InvalidArgumentErrorBuilder()
           << "what a `trusted` function writes is not known, so it can't be "
              "beside a `field`";
  }
  if (!spec.stand_ins.empty() && !spec.fields.empty()) {
    return InvalidArgumentErrorBuilder()
           << "a `stand_in` may write any bytes, so it can't be beside a "
              "`field`";
  }
  // The handler is called when there is no memory left, to free some.
  if (!spec.frees_none.empty() && program.has_value() &&
      absl::StrContains(*program, "@_ZSt15set_new_handlerPFvvE")) {
    return InvalidArgumentErrorBuilder()
           << "a `frees_none` in a program that calls std::set_new_handler: "
              "what `new` calls then may free anything";
  }
  // crux has no end of an empty map to compare with, and no copy of a `program`
  // that is none.
  RETURN_IF_ERROR(spec.of.empty() ? absl::OkStatus() : CheckOf(spec, program));
  return spec;
}

}  // namespace

std::string CxxName(std::string_view symbol) {
  return SignatureOf(std::string(symbol)).value_or(std::string(symbol));
}

absl::StatusOr<std::vector<std::vector<std::string>>> SpecLines(
    std::string_view text, std::optional<std::string_view> before,
    std::optional<std::string_view> now) {
  std::vector<std::vector<std::string>> lines;
  Symbols old_symbols(before.value_or(""));
  Symbols new_symbols(now.value_or(""));
  bool has_program = before.has_value() || now.has_value();
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    std::vector<std::string> words;
    if (has_program) {
      ASSIGN_OR_RETURN(words, SpecWords(line));
    } else {
      words = absl::StrSplit(line.substr(0, line.find('#')), ' ',
                             absl::SkipWhitespace());
    }
    if (words.empty()) continue;
    if (words.size() == 1) {
      return InvalidArgumentErrorBuilder() << "a word alone: " << words[0];
    }
    if (has_program) {
      RETURN_IF_ERROR(ResolveLine(words, old_symbols,
                                  now.has_value() ? &new_symbols : nullptr));
    }
    lines.push_back(std::move(words));
  }
  return lines;
}

absl::StatusOr<Spec> ParseSpec(std::string_view text,
                               std::optional<std::string_view> program,
                               SpecWriter writer) {
  return ReadSpec(text, program, std::nullopt, writer);
}

absl::StatusOr<Spec> ParseSpecOfTwo(std::string_view text,
                                    std::optional<std::string_view> before,
                                    std::optional<std::string_view> now) {
  ASSIGN_OR_RETURN(Spec spec, ReadSpec(text, before, now, SpecWriter::kAuthor));
  std::vector<std::pair<std::string_view, bool>> kinds = {
      {"true", !spec.proved.empty()},
      {"from_entry", !spec.from_entry.empty()},
      {"never", !spec.never.empty()},
      {"ends", !spec.ending.empty()},
      {"trusted", !spec.trusted.empty()},
      {"keeps_none` or `keeps_only", !spec.keeps_only.empty()},
      {"frees_none", !spec.frees_none.empty()},
      {"owed", !spec.owed.empty()},
      {"changes_nothing` or `changes_only", !spec.changes_only.empty()},
      {"sets", !spec.sets.empty()},
      {"stand_in", !spec.stand_ins.empty()},
      {"assembly", !spec.assembly.empty()},
      {"right", !spec.rights.empty()}};
  for (auto [kind, is_there] : kinds) {
    if (is_there) {
      return InvalidArgumentErrorBuilder()
             << "`" << kind << "` is of one program, and here are two";
    }
  }
  return spec;
}

std::vector<std::string> PredicatesOf(const Spec &spec) {
  std::vector<std::string> all;
  for (const auto *of_functions : {&spec.required, &spec.trusted}) {
    for (const auto &[of, predicates] : *of_functions) {
      all.insert(all.end(), predicates.begin(), predicates.end());
    }
  }
  for (const auto &[of, lines] : spec.right_lines) {
    for (const RightLine &line : lines) {
      if (!line.unless.empty()) all.push_back(line.unless);
    }
  }
  for (const auto *of_blocks : {&spec.held, &spec.following, &spec.ending}) {
    for (const auto &[at, predicates] : *of_blocks) {
      all.insert(all.end(), predicates.begin(), predicates.end());
    }
  }
  return all;
}

std::vector<std::string> AssemblyOf(const Spec &spec) {
  std::vector<std::string> names;
  for (const std::string &name : spec.assembly) {
    names.push_back(absl::StrCat(kAssemblyOf, name));
    names.push_back(absl::StrCat(kStandInOf, name));
  }
  return names;
}

std::vector<std::string> RootsOf(const Spec &spec) {
  if (spec.entries.empty()) return {};
  std::vector<std::string> roots = PredicatesOf(spec);
  roots.insert(roots.end(), spec.entries.begin(), spec.entries.end());
  for (const auto &[now, old] : spec.old_names) {
    if (absl::c_linear_search(spec.entries, old)) roots.push_back(now);
  }
  for (const std::string &name : AssemblyOf(spec)) roots.push_back(name);
  return roots;
}

std::vector<std::string> TrustedOf(const Spec &spec) {
  std::vector<std::string> names;
  names.reserve(spec.trusted.size());
  for (const auto &[name, predicates] : spec.trusted) names.push_back(name);
  return names;
}

}  // namespace bedrock
