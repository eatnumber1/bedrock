// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// The text is cut, not the Module that ir.h reads from it: nothing is said in
// another way than llvm-dis said it. A name is followed wherever it stands,
// which is at least where ir.h follows it.
#include "bedrock/equivalence/cut.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/equivalence/crux_proofs.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/equivalence/twins.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

bool IsDigit(char c) {
  return absl::ascii_isdigit(static_cast<unsigned char>(c));
}

bool IsNameCharacter(char c) {
  return absl::ascii_isalnum(static_cast<unsigned char>(c)) || c == '_' ||
         c == '.' || c == '$' || c == '-';
}

// A name in a text: where it is, without its mark and quotation marks.
struct Ref {
  size_t begin = 0;
  char mark = 0;  // @ of a global, % of a type or a register, # or !
  std::string_view name = {};

  std::string key() const { return absl::StrCat(std::string(1, mark), name); }
};

// Where the text that begins at `at` ends.
size_t EndOfText(std::string_view text, size_t at) {
  size_t end = text.find('"', at + 1);
  return end == std::string_view::npos ? text.size() : end + 1;
}

// Where the name that begins at `at`, behind `mark`, ends.
size_t EndOfName(std::string_view text, size_t at, char mark) {
  bool is_word = mark == '@' || mark == '%';
  if (is_word && text.substr(at).starts_with('"')) return EndOfText(text, at);
  // Of attributes and metadata, those with a number alone.
  while (at < text.size() &&
         (is_word ? IsNameCharacter(text[at]) : IsDigit(text[at]))) {
    ++at;
  }
  return at;
}

std::vector<Ref> RefsIn(std::string_view text) {
  static constexpr std::string_view kMarks = "@%#!";
  std::vector<Ref> refs;
  size_t at = 0;
  while (at < text.size()) {
    char c = text[at];
    if (c == '"') {
      at = EndOfText(text, at);
      continue;
    }
    ++at;
    if (!absl::StrContains(kMarks, c)) continue;
    std::string_view name = text.substr(at, EndOfName(text, at, c) - at);
    size_t begin = at;
    at += name.size();
    if (name.starts_with('"')) {
      name = name.substr(1, name.size() - 2);
      ++begin;
    }
    if (name.empty()) continue;
    refs.push_back({.begin = begin, .mark = c, .name = name});
  }
  return refs;
}

// Without the comment, which may have the numbers of other things.
std::string_view WithoutComment(std::string_view line) {
  size_t at = 0;
  while (at < line.size() && line[at] != ';') {
    at = line[at] == '"' ? EndOfText(line, at) : at + 1;
  }
  return absl::StripTrailingAsciiWhitespace(line.substr(0, at));
}

// Without the metadata at its end that says nothing to a proof (ir.cc), and
// has numbers of other things, such as of a line of a source file.
std::string_view WithoutHints(std::string_view line) {
  static constexpr std::string_view kHints[] = {
      "tbaa", "tbaa.struct", "llvm.loop", "srcloc",
      "prof", "dbg",         "annotation"};
  constexpr std::string_view kBegin = ", !";
  for (size_t at = line.rfind(kBegin); at != std::string_view::npos;
       at = line.rfind(kBegin)) {
    std::pair<std::string_view, std::string_view> hint = absl::StrSplit(
        line.substr(at + kBegin.size()), absl::MaxSplits(" !", 1));
    if (!absl::c_linear_search(kHints, hint.first) ||
        !absl::c_all_of(hint.second, IsDigit)) {
      break;
    }
    line = line.substr(0, at);
  }
  return line;
}

// What the program has, by its mark and name.
using Items = absl::btree_map<std::string, std::string>;

absl::Status Add(std::string_view key, std::string text, Items &items) {
  if (items.emplace(std::string(key), std::move(text)).second) {
    return absl::OkStatus();
  }
  return InvalidArgumentErrorBuilder() << "two of " << key;
}

// The mark and name of what `line` begins, or nothing of what no proof reads.
absl::StatusOr<std::string> KeyOf(std::string_view line) {
  if (line.starts_with("source_filename") || line.starts_with("target ") ||
      line.starts_with('$') ||
      // Metadata with a name, which nothing of a proof names.
      (line.starts_with('!') && line.find_first_of("0123456789") != 1)) {
    return "";
  }
  bool is_function =
      line.starts_with("define ") || line.starts_with("declare ");
  bool is_named = line.starts_with('@') || line.starts_with('%') ||
                  line.starts_with('!') || line.starts_with("attributes #");
  for (const Ref &ref : RefsIn(line)) {
    if (!is_named && (!is_function || ref.mark != '@')) continue;
    if (ref.mark == '%' && absl::c_all_of(ref.name, IsDigit)) {
      return UnimplementedErrorBuilder() << "a type without a name: " << line;
    }
    return ref.key();
  }
  return UnimplementedErrorBuilder() << "an unknown line: " << line;
}

// Whether `line` is one of the assembly outside of all functions: its first, or
// one more text of it.
bool IsOfAssembly(std::string_view line) {
  return line.starts_with("module asm \"") || line.starts_with("module asm(") ||
         absl::StripLeadingAsciiWhitespace(line).starts_with('"');
}

// Adds `line` to `body`, and that to `items` with its last line.
absl::Status AddLine(const std::string &key, std::string_view line,
                     std::string &body, Items &items) {
  absl::StrAppend(&body, "\n", WithoutHints(line));
  if (line != "}") return absl::OkStatus();
  return Add(key, std::exchange(body, {}), items);
}

// What is in `program`. That assembly has no name, and goes to `assembly`.
absl::StatusOr<Items> ItemsOf(std::string_view program, std::string &assembly) {
  Items items;
  // Of the function whose lines these are.
  std::string key;
  std::string body;
  for (std::string_view line : absl::StrSplit(program, '\n')) {
    line = WithoutComment(line);
    if (line.empty()) continue;
    if (!body.empty()) {
      RETURN_IF_ERROR(AddLine(key, line, body, items));
      continue;
    }
    if (IsOfAssembly(line)) {
      absl::StrAppend(&assembly, line, "\n");
      continue;
    }
    ASSIGN_OR_RETURN(key, KeyOf(line));
    if (key.empty()) continue;
    if (line.starts_with("define ")) {
      body = std::string(line);
    } else {
      RETURN_IF_ERROR(Add(key, std::string(line), items));
    }
  }
  if (!body.empty()) {
    return InvalidArgumentErrorBuilder() << "no end of " << key;
  }
  return items;
}

// A proof does not follow into what is trusted, so its body is not in the cut.
void Declare(const Spec &spec, Items &items) {
  for (const auto &[name, predicates] : spec.trusted) {
    auto found = items.find(absl::StrCat("@", name));
    if (found == items.end()) continue;
    std::string_view line = found->second;
    line = line.substr(0, line.find('\n'));
    if (!absl::ConsumePrefix(&line, "define ")) continue;
    absl::ConsumeSuffix(&line, " {");
    found->second = absl::StrCat("declare ", line);
  }
}

// The keys of `roots` and of all that they name, and so on, in an order that
// depends on these alone. What is not there is left out: AllNamed.
std::vector<std::string> Closure(const Items &items,
                                 const absl::btree_set<std::string> &roots) {
  std::vector<std::string> order;
  absl::flat_hash_set<std::string> seen;
  auto add = [&](std::string key) {
    if (items.contains(key) && seen.insert(key).second) {
      order.push_back(std::move(key));
    }
  };
  for (const std::string &root : roots) add(absl::StrCat("@", root));
  // NOLINTNEXTLINE(modernize-loop-convert): it grows while it is walked.
  for (size_t i = 0; i < order.size(); ++i) {
    for (const Ref &ref : RefsIn(items.at(order[i]))) add(ref.key());
  }
  return order;
}

// That `roots` are there, and all that is named in `order`.
absl::Status AllNamed(const Items &items,
                      const absl::btree_set<std::string> &roots,
                      const std::vector<std::string> &order) {
  for (const std::string &root : roots) {
    if (!items.contains(absl::StrCat("@", root))) {
      return InvalidArgumentErrorBuilder() << "no function " << root;
    }
  }
  for (const std::string &key : order) {
    for (const Ref &ref : RefsIn(items.at(key))) {
      // What is no type is a register.
      if (ref.mark == '%' || items.contains(ref.key())) continue;
      return InvalidArgumentErrorBuilder() << "nothing is named " << ref.key();
    }
  }
  return absl::OkStatus();
}

// The predicates of the lines about `name`, and `name` if it is a claim.
std::vector<std::string> AskedBy(const Spec &spec, const std::string &name) {
  std::vector<std::string> asked;
  auto add = [&](const std::vector<std::string> &predicates) {
    asked.insert(asked.end(), predicates.begin(), predicates.end());
  };
  if (auto found = spec.required.find(name); found != spec.required.end()) {
    add(found->second);
  }
  if (auto found = spec.trusted.find(name); found != spec.trusted.end()) {
    add(found->second);
  }
  if (auto found = spec.right_lines.find(name);
      found != spec.right_lines.end()) {
    for (const RightLine &line : found->second) {
      if (!line.unless.empty()) asked.push_back(line.unless);
    }
  }
  for (const auto *of_blocks : {&spec.held, &spec.following, &spec.ending}) {
    for (const auto &[at, predicates] : *of_blocks) {
      if (at.first == name) add(predicates);
    }
  }
  if (absl::c_linear_search(spec.proved, name)) asked.push_back(name);
  return asked;
}

// That the `trusted` lines of `spec` are about what some claim comes to, and
// that all is there that any claim names. The proof of a cut can't tell.
absl::Status CheckWhole(const Items &items, const Spec &spec) {
  std::vector<std::string> all = RootsOf(spec);
  absl::btree_set<std::string> roots(all.begin(), all.end());
  std::vector<std::string> order = Closure(items, roots);
  RETURN_IF_ERROR(AllNamed(items, roots, order));
  absl::flat_hash_set<std::string> whole(order.begin(), order.end());
  for (const auto &[name, predicates] : spec.trusted) {
    if (spec.never.contains(name) || whole.contains("@" + name)) continue;
    return InvalidArgumentErrorBuilder()
           << "no proof comes to " << name << ", which is trusted";
  }
  for (const auto &[name, function] : spec.stand_ins) {
    if (whole.contains("@" + name)) continue;
    return InvalidArgumentErrorBuilder()
           << "no proof comes to the stand-in " << name;
  }
  return absl::OkStatus();
}

// What the proof of `claim`, or of all claims, comes to.
absl::StatusOr<std::vector<std::string>> Reached(
    const Items &items, const Spec &spec,
    std::optional<std::string_view> claim) {
  RETURN_IF_ERROR(CheckWhole(items, spec));
  std::vector<std::string> all = RootsOf(spec);
  absl::btree_set<std::string> roots(all.begin(), all.end());
  if (claim.has_value()) {
    if (!absl::c_linear_search(spec.proved, *claim)) {
      return InvalidArgumentErrorBuilder() << "no `true` line has " << *claim;
    }
    roots = {std::string(*claim)};
  }
  // A function of a `never` line has to be there, whatever comes to it.
  roots.insert(spec.never.begin(), spec.never.end());
  // No name leads to these: what is in their place is found by its text.
  std::vector<std::string> assembly = AssemblyOf(spec);
  roots.insert(assembly.begin(), assembly.end());
  std::vector<std::string> order;
  size_t before = 0;
  while (before != roots.size()) {
    before = roots.size();
    order = Closure(items, roots);
    for (const std::string &key : order) {
      if (!key.starts_with('@')) continue;
      std::vector<std::string> asked = AskedBy(spec, key.substr(1));
      roots.insert(asked.begin(), asked.end());
    }
  }
  return order;
}

// `word` as spec.cc reads it again as one.
std::string Written(const std::string &word) {
  bool has_space = word.find_first_of(" \t#") != std::string::npos;
  return has_space ? absl::StrCat("\"", word, "\"") : word;
}

// The function of which a line says what is trusted, or none. Behind some words
// the name of a right comes first.
std::optional<std::string_view> TrustedOfLine(
    const std::vector<std::string> &words) {
  static constexpr std::string_view kKinds[] = {
      "trusted",    "owed",         "keeps_none",      "keeps_only",
      "frees_none", "changes_only", "changes_nothing", "sets",
      "takes_none"};
  static constexpr std::string_view kOfARight[] = {"makes", "uses", "needs",
                                                   "passes"};
  if (absl::c_linear_search(kKinds, words[0])) return words[1];
  if (absl::c_linear_search(kOfARight, words[0])) return words[2];
  return std::nullopt;
}

// Those of the `lines` of the specification that are about what is in `kept`,
// or all of them if there is no claim.
absl::StatusOr<std::string> CutSpec(
    const std::vector<std::vector<std::string>> &lines, const Spec &spec,
    const Items &items, const absl::flat_hash_set<std::string> &kept,
    bool has_claim) {
  static constexpr std::string_view kOfFunctions[] = {
      "true",  "requires", "holds", "follows",  "ends",
      "apart", "inline",   "case",  "stand_in", "from_entry"};
  std::string cut;
  for (const std::vector<std::string> &words : lines) {
    if (absl::c_linear_search(kOfFunctions, words[0])) {
      std::string key = absl::StrCat("@", words[1]);
      if (!items.contains(key)) {
        return InvalidArgumentErrorBuilder() << "no function " << words[1];
      }
      if (has_claim && !kept.contains(key)) continue;
    }
    // The claim owes nothing of what it never calls. A line about what nobody
    // trusts stays, as the proof has to refuse it.
    std::optional<std::string_view> trusted = TrustedOfLine(words);
    if (has_claim && trusted.has_value() && spec.trusted.contains(*trusted) &&
        !kept.contains(absl::StrCat("@", *trusted))) {
      continue;
    }
    std::vector<std::string> written;
    written.reserve(words.size());
    for (const std::string &word : words) written.push_back(Written(word));
    absl::StrAppend(&cut, absl::StrJoin(written, " "), "\n");
  }
  return cut;
}

// A variable that only this program names, whose number other code may move.
bool IsLocalVariable(std::string_view text) {
  std::pair<std::string_view, std::string_view> sides =
      absl::StrSplit(text, absl::MaxSplits(" = ", 1));
  return text.starts_with('@') && !absl::StrContains(text, " alias ") &&
         (sides.second.starts_with("private ") ||
          sides.second.starts_with("internal "));
}

std::string_view WithoutNumber(std::string_view name) {
  size_t end = name.find_last_not_of("0123456789");
  bool is_numbered = end != std::string_view::npos && end + 1 < name.size() &&
                     name[end] == '.';
  return is_numbered ? name.substr(0, end) : name;
}

// A name for what had `wanted`, which nothing of its mark has yet.
std::string FreeName(char mark, std::string_view wanted,
                     absl::flat_hash_set<std::string> &taken) {
  std::string name(wanted);
  for (size_t i = 1;
       !taken.insert(absl::StrCat(std::string(1, mark), name)).second; ++i) {
    name = absl::StrCat(wanted, ".", i);
  }
  return name;
}

// The new names, by key, of what is numbered.
absl::flat_hash_map<std::string, std::string> Renumber(
    const Items &items, const std::vector<std::string> &order,
    bool keeps_types) {
  auto is_numbered = [&](const std::string &key) {
    return key.starts_with('%') ? !keeps_types : IsLocalVariable(items.at(key));
  };
  absl::flat_hash_set<std::string> taken;
  for (const std::string &key : order) {
    if (!is_numbered(key)) taken.insert(key);
  }
  absl::flat_hash_map<std::string, std::string> names;
  size_t groups = 0;
  size_t nodes = 0;
  for (const std::string &key : order) {
    if (key.starts_with('#')) {
      names[key] = absl::StrCat(groups++);
    } else if (key.starts_with('!')) {
      names[key] = absl::StrCat(nodes++);
    } else if (is_numbered(key)) {
      // llvm-dis gives structs with the same members one of their names, and
      // which one depends on the rest of the program.
      std::string_view wanted =
          key.starts_with('%') ? "t"
                               : WithoutNumber(std::string_view(key).substr(1));
      names[key] = FreeName(key.front(), wanted, taken);
    }
  }
  return names;
}

std::string Rewrite(
    std::string_view text,
    const absl::flat_hash_map<std::string, std::string> &names) {
  std::string written;
  size_t done = 0;
  for (const Ref &ref : RefsIn(text)) {
    auto found = names.find(ref.key());
    if (found == names.end()) continue;
    // A new name of a type needs no quotation marks.
    size_t quotes = ref.mark == '%' && text[ref.begin - 1] == '"' ? 1 : 0;
    absl::StrAppend(&written, text.substr(done, ref.begin - quotes - done),
                    found->second);
    done = ref.begin + ref.name.size() + quotes;
  }
  absl::StrAppend(&written, text.substr(done));
  return written;
}

// Where llvm-dis writes it: ir.h needs a type before what has a value of it.
enum class Rank : uint8_t {
  kType,
  kVariable,
  kFunction,
  kAttributes,
  kMetadata
};

Rank RankOf(std::string_view text) {
  if (text.starts_with('%')) return Rank::kType;
  if (text.starts_with('@')) return Rank::kVariable;
  if (text.starts_with('d')) return Rank::kFunction;
  return text.starts_with('a') ? Rank::kAttributes : Rank::kMetadata;
}

}  // namespace

absl::StatusOr<Cut> CutOf(std::string_view program, std::string_view spec,
                          std::optional<std::string_view> claim,
                          SpecWriter writer) {
  ASSIGN_OR_RETURN(std::vector<std::vector<std::string>> lines,
                   SpecLines(spec, program));
  ASSIGN_OR_RETURN(Spec parsed, ParseSpec(spec, program, writer));
  Cut cut;
  ASSIGN_OR_RETURN(Items items, ItemsOf(program, cut.program));
  Declare(parsed, items);
  ASSIGN_OR_RETURN(std::vector<std::string> order,
                   Reached(items, parsed, claim));
  absl::flat_hash_set<std::string> kept(order.begin(), order.end());
  // Of fields kept apart, each struct of a size may be what is cleared or
  // copied, and the specification has their names.
  bool keeps_types = !parsed.fields.empty() || !parsed.new_members.empty() ||
                     !parsed.allocators.empty() || !parsed.releasers.empty() ||
                     !parsed.differences.empty();
  if (keeps_types) {
    absl::btree_set<std::string> types;
    for (const auto &[key, text] : items) {
      if (key.starts_with('%') && !kept.contains(key)) types.insert(key);
    }
    order.insert(order.end(), types.begin(), types.end());
  }
  absl::flat_hash_map<std::string, std::string> names =
      Renumber(items, order, keeps_types);
  absl::c_stable_sort(order, [&](const auto &a, const auto &b) {
    return RankOf(items.at(a)) < RankOf(items.at(b));
  });
  for (const std::string &key : order) {
    absl::StrAppend(&cut.program, Rewrite(items.at(key), names), "\n");
  }
  if (keeps_types) {
    absl::StrAppend(&cut.program, TwinLines(TwinsIn(program)),
                    NamesMayBeLost(program) ? kLinkedByLlvmLink : "");
  }
  absl::StrAppend(&cut.program, CruxProofLines(CruxProofsIn(program)));
  ASSIGN_OR_RETURN(
      cut.spec, CutSpec(lines, parsed, items, kept, claim.has_value()));
  return cut;
}

}  // namespace bedrock
