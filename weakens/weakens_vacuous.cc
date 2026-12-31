// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "weakens/weakens_vacuous.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/strip.h"
#include "weakens/weakens.h"
#include "weakens/weakens_config.h"
#include "weakens/weakens_rosters.h"

// The rule (russ, 2026-12-31: "It's not a weakening if the test is vacuous.
// Please make the weakening check understand that."). What a compatibility
// attribute leaves a target out of is read as a set: the settings whose key of
// a `select` gives `@platforms//:incompatible`, and, as itself, each
// constraint of a list and each expression that is not read. What a change
// adds to the set is a finding, unless every element of it is a setting for
// which the target's `deps` named, at the range's parent, a library of the
// config's `vacuous` lines. Whatever is not read is a finding.

namespace groundrules {
namespace {

constexpr std::string_view kIncompatible = "?@platforms//:incompatible";
constexpr std::string_view kDefaultCondition = "//conditions:default";
// Constants within constants, more than any tree has: one that holds itself
// ends here, as not read.
constexpr int kDeepest = 8;
// The tokens of the shortest attribute of a call: a name, `=` and a value.
constexpr size_t kShortestAttribute = 3;

// The settings, and after a `?` whatever else.
using Excluded = absl::btree_set<std::string>;

// The tokens from `begin` up to `end`.
struct Range {
  size_t begin = 0;
  size_t end = 0;
};

// The directory of the file `path`, with its `/`; empty at the root.
std::string_view DirectoryOf(std::string_view path) {
  return path.substr(0, path.rfind('/') + 1);
}

// The file that the label of a `load` in a file of `directory` names in this
// repository; none for another repository's.
std::optional<std::string> PathOf(std::string_view label,
                                  std::string_view directory) {
  if (label.starts_with('@')) return std::nullopt;
  if (absl::ConsumePrefix(&label, "//")) directory = "";
  absl::ConsumePrefix(&label, ":");
  std::string path = absl::StrCat(directory, label);
  if (size_t colon = path.find(':'); colon != std::string::npos) {
    path[colon] = '/';
  }
  return path;
}

// What a `load` gives a name.
struct Loaded {
  std::string label;
  std::string original;
};

// A BUILD or .bzl file: its tokens, its constants and what it loads.
class Module {
 public:
  Module(std::string path, std::string text)
      : path_(std::move(path)),
        text_(std::move(text)),
        tokens_(TokensOf(text_)) {
    ReadStatements();
  }
  // The tokens point into the text.
  Module(const Module &) = delete;
  Module &operator=(const Module &) = delete;
  Module(Module &&) = delete;
  Module &operator=(Module &&) = delete;
  ~Module() = default;

  std::string_view path() const { return path_; }
  const std::vector<Token> &tokens() const { return tokens_; }

  bool Is(size_t at, std::string_view text) const {
    return at < tokens_.size() && tokens_[at].text == text;
  }

  // Past the token at `at`, or past the bracket that it opens.
  size_t After(size_t at) const {
    return Opens(tokens_[at]) ? tokens_[at].partner + 1 : at + 1;
  }

  // The parts of `range` between the `separator`s that are in no bracket.
  std::vector<Range> Parts(Range range, std::string_view separator) const {
    std::vector<Range> parts;
    size_t begin = range.begin;
    for (size_t at = range.begin; at < range.end; at = After(at)) {
      if (!Is(at, separator)) continue;
      parts.push_back({.begin = begin, .end = at});
      begin = at + 1;
    }
    if (begin < range.end) parts.push_back({.begin = begin, .end = range.end});
    return parts;
  }

  // The inside of `range` when it is one bracket that `opener` opens.
  std::optional<Range> Inside(Range range, std::string_view opener) const {
    if (range.begin >= range.end || !Is(range.begin, opener) ||
        tokens_[range.begin].partner != range.end - 1) {
      return std::nullopt;
    }
    return Range{.begin = range.begin + 1, .end = range.end - 1};
  }

  // The source text of `range`, which is not empty.
  std::string_view Source(Range range) const {
    std::string_view last = tokens_[range.end - 1].text;
    size_t begin =
        static_cast<size_t>(tokens_[range.begin].text.data() - text_.data());
    size_t end = static_cast<size_t>(last.data() - text_.data()) + last.size();
    return std::string_view(text_).substr(begin, end - begin);
  }

  // The tokens of `range` with a space between them: what two expressions
  // that differ in layout share.
  std::string Joined(Range range) const {
    std::string joined;
    for (size_t at = range.begin; at < range.end; ++at) {
      absl::StrAppend(&joined, tokens_[at].text, " ");
    }
    return joined;
  }

  std::optional<Range> Constant(std::string_view name) const {
    auto found = constants_.find(name);
    if (found == constants_.end()) return std::nullopt;
    return found->second;
  }

  const Loaded *absl_nullable Load(std::string_view name) const {
    auto found = loads_.find(name);
    return found == loads_.end() ? nullptr : &found->second;
  }

  // The string that `range` is: written there, or given to `Label`, `str` or
  // `own` (a label as its repository's callers read it).
  // NOLINTNEXTLINE(misc-no-recursion): as deep as the calls.
  std::optional<std::string> StringOf(Range range) const {
    if (range.end == range.begin + 1 && IsString(tokens_[range.begin])) {
      return std::string(WordsOf(tokens_[range.begin]));
    }
    bool reads = Is(range.begin, "Label") || Is(range.begin, "str") ||
                 Is(range.begin, "own");
    if (!reads || !Is(range.begin + 1, "(") ||
        tokens_[range.begin + 1].partner != range.end - 1) {
      return std::nullopt;
    }
    return StringOf({.begin = range.begin + 2, .end = range.end - 1});
  }

 private:
  // The constants and the loads of the statements at the left margin.
  void ReadStatements() {
    std::optional<std::string_view> constant;
    for (size_t at = 0; at < tokens_.size(); at = After(at)) {
      if (tokens_[at].column != 0) continue;
      if (constant) constants_[*constant].end = at;
      constant.reset();
      if (IsName(tokens_[at]) && Is(at + 1, "=")) {
        constant = tokens_[at].text;
        constants_[*constant] = {.begin = at + 2, .end = tokens_.size()};
      } else if (Is(at, "load") && Is(at + 1, "(")) {
        ReadLoad({.begin = at + 2, .end = tokens_[at + 1].partner});
      }
    }
  }

  void ReadLoad(Range arguments) {
    std::string label;
    for (Range part : Parts(arguments, ",")) {
      std::string original(WordsOf(tokens_[part.end - 1]));
      if (label.empty()) {
        label = std::move(original);
        continue;
      }
      std::string_view name = part.end - part.begin > 1
                                  ? tokens_[part.begin].text
                                  : WordsOf(tokens_[part.begin]);
      loads_[name] = {.label = label, .original = std::move(original)};
    }
  }

  std::string path_;
  std::string text_;
  std::vector<Token> tokens_;
  absl::flat_hash_map<std::string_view, Range> constants_;
  absl::flat_hash_map<std::string_view, Loaded> loads_;
};

// The expressions of one side of a change, and the files they are read
// through.
class Side {
 public:
  Side(ReadFile read, ReadAt at) : read_(read), at_(at) {}

  // What the value `range` of `module` leaves a target out of: a `+` of
  // lists, of `select`s and of the names of those.
  // NOLINTNEXTLINE(misc-no-recursion): `depth` ends it.
  absl::StatusOr<Excluded> Read(const Module &module, Range range, int depth) {
    Excluded excluded;
    for (Range term : module.Parts(range, "+")) {
      ASSIGN_OR_RETURN(Excluded more, ReadTerm(module, term, depth));
      excluded.merge(more);
    }
    return excluded;
  }

 private:
  // NOLINTNEXTLINE(misc-no-recursion): `depth` ends it.
  absl::StatusOr<Excluded> ReadTerm(const Module &module, Range term,
                                    int depth) {
    Excluded unread = {absl::StrCat("?", module.Joined(term))};
    if (std::optional<Range> list = module.Inside(term, "[")) {
      Excluded constraints;
      for (Range element : module.Parts(*list, ",")) {
        constraints.insert(absl::StrCat(
            "?", module.StringOf(element).value_or(module.Joined(element))));
      }
      return constraints;
    }
    if (module.Is(term.begin, "select")) {
      return ReadSelect(module, term, depth);
    }
    if (term.end != term.begin + 1 || depth >= kDeepest) return unread;
    std::string_view name = module.tokens()[term.begin].text;
    if (std::optional<Range> constant = module.Constant(name)) {
      return Read(module, *constant, depth + 1);
    }
    const Loaded *absl_nullable load = module.Load(name);
    if (load == nullptr) return unread;
    Excluded elsewhere = {
        absl::StrCat("?", load->original, " of ", load->label)};
    std::optional<std::string> path =
        PathOf(load->label, DirectoryOf(module.path()));
    if (!path) return elsewhere;
    ASSIGN_OR_RETURN(const Module *absl_nullable other, Open(*path));
    if (other == nullptr) return elsewhere;
    std::optional<Range> constant = other->Constant(load->original);
    if (!constant) return elsewhere;
    return Read(*other, *constant, depth + 1);
  }

  // `select({KEY: VALUE, ...})`: the settings whose value leaves the target
  // out. The others, the default among them, must leave nothing out; else the
  // whole is not read.
  // NOLINTNEXTLINE(misc-no-recursion): `depth` ends it.
  absl::StatusOr<Excluded> ReadSelect(const Module &module, Range term,
                                      int depth) {
    Excluded unread = {absl::StrCat("?", module.Joined(term))};
    std::optional<Range> call =
        module.Inside({.begin = term.begin + 1, .end = term.end}, "(");
    if (!call) return unread;
    std::vector<Range> arguments = module.Parts(*call, ",");
    if (arguments.empty()) return unread;
    std::optional<Range> dict = module.Inside(arguments.front(), "{");
    if (!dict) return unread;
    Excluded excluded;
    for (Range entry : module.Parts(*dict, ",")) {
      std::vector<Range> pair = module.Parts(entry, ":");
      if (pair.size() != 2) return unread;
      std::optional<std::string> key = module.StringOf(pair[0]);
      if (!key) return unread;
      ASSIGN_OR_RETURN(Excluded value, Read(module, pair[1], depth));
      if (value.empty()) continue;
      if (*key == kDefaultCondition ||
          value != Excluded{std::string(kIncompatible)}) {
        return unread;
      }
      excluded.insert(*std::move(key));
    }
    return excluded;
  }

  absl::StatusOr<const Module *absl_nullable> Open(const std::string &path) {
    auto found = modules_.find(path);
    if (found == modules_.end()) {
      ASSIGN_OR_RETURN(std::optional<std::string> text, read_(at_, path));
      std::unique_ptr<Module> module =
          text ? std::make_unique<Module>(path, *std::move(text)) : nullptr;
      found = modules_.emplace(path, std::move(module)).first;
    }
    return found->second.get();
  }

  ReadFile read_;
  ReadAt at_;
  absl::flat_hash_map<std::string, std::unique_ptr<Module>> modules_;
};

// A call of a test rule in a BUILD file: what names it, and the value of each
// attribute with the token of the attribute's name before it.
struct TestCall {
  std::string name;
  absl::flat_hash_map<std::string_view, Range> attributes = {};
};

// The call of the test rule `macro` with `arguments`. It is named by the
// first string of its `name`, which a respelled name keeps.
TestCall ReadCall(const Module &module, std::string_view macro,
                  Range arguments) {
  const std::vector<Token> &tokens = module.tokens();
  TestCall call = {.name = std::string(macro)};
  for (Range argument : module.Parts(arguments, ",")) {
    if (argument.end < argument.begin + kShortestAttribute ||
        !module.Is(argument.begin + 1, "=")) {
      continue;
    }
    std::string_view attribute = tokens[argument.begin].text;
    Range value = {.begin = argument.begin + 2, .end = argument.end};
    call.attributes[attribute] = value;
    if (attribute != "name") continue;
    call.name = module.Joined(value);
    for (size_t i = value.begin; i < value.end; ++i) {
      if (!IsString(tokens[i])) continue;
      call.name = std::string(WordsOf(tokens[i]));
      break;
    }
  }
  return call;
}

// The calls of test rules of `module`.
std::vector<TestCall> TestCalls(
    const Module &module, const absl::flat_hash_set<std::string> &macros) {
  std::vector<TestCall> calls;
  const std::vector<Token> &tokens = module.tokens();
  for (size_t at = 0; at + 1 < tokens.size(); ++at) {
    std::string_view macro = tokens[at].text;
    if (!IsName(tokens[at]) || !module.Is(at + 1, "(") ||
        !(macro.ends_with("_test") || macros.contains(macro))) {
      continue;
    }
    calls.push_back(ReadCall(module, macro,
                             {.begin = at + 2, .end = tokens[at + 1].partner}));
  }
  return calls;
}

// The calls of `before` that have the name of `call`. None: a new target.
std::vector<const TestCall *absl_nonnull> Were(
    const TestCall &call, const std::vector<TestCall> &before) {
  std::vector<const TestCall *absl_nonnull> were;
  for (const TestCall &old : before) {
    if (old.name == call.name) were.push_back(&old);
  }
  return were;
}

// The change of one BUILD file, and what reads its sides.
struct Judged {
  const Module &before;
  const Module &after;
  Side &old_side;
  Side &new_side;
  const absl::flat_hash_set<std::string> &macros;
  const WeakensConfig &config;
  const ReadFile &read;
};

// Whether the `deps` of `call` of `module` name `label`: a string of a list
// written there, a term of a `+`.
bool DependsOn(const Module &module, const TestCall &call,
               std::string_view label) {
  auto deps = call.attributes.find("deps");
  if (deps == call.attributes.end()) return false;
  return absl::c_any_of(module.Parts(deps->second, "+"), [&](Range term) {
    std::optional<Range> list = module.Inside(term, "[");
    if (!list) return false;
    return absl::c_any_of(module.Parts(*list, ","), [&](Range element) {
      return element.end == element.begin + 1 &&
             IsString(module.tokens()[element.begin]) &&
             WordsOf(module.tokens()[element.begin]) == label;
    });
  });
}

// Whether the target of `call` checked nothing in any of the builds `newly`
// before the range: it depended on a library that sees to that.
absl::StatusOr<bool> CheckedNothing(const Judged &judged, const TestCall &call,
                                    const Excluded &newly) {
  std::string path(judged.after.path());
  ASSIGN_OR_RETURN(std::optional<std::string> text,
                   judged.read(ReadAt::kRangeParent, path));
  if (!text) return false;
  Module base(path, *std::move(text));
  std::vector<TestCall> calls = TestCalls(base, judged.macros);
  std::vector<const TestCall *absl_nonnull> had = Were(call, calls);
  return !had.empty() && absl::c_all_of(newly, [&](const std::string &setting) {
    return absl::c_any_of(
        judged.config.vacuous, [&](const VacuousLibrary &library) {
          return library.setting == setting &&
                 absl::c_all_of(had, [&](const TestCall *absl_nonnull old) {
                   return DependsOn(base, *old, library.label);
                 });
        });
  });
}

// The finding for `attribute` of `call`, which was `were`, if there is one.
absl::StatusOr<std::optional<WeakensFinding>> Judge(
    const Judged &judged, const TestCall &call,
    const std::vector<const TestCall *absl_nonnull> &were,
    std::string_view attribute) {
  auto value = call.attributes.find(attribute);
  if (value == call.attributes.end()) return std::nullopt;
  ASSIGN_OR_RETURN(Excluded newly,
                   judged.new_side.Read(judged.after, value->second, 0));
  // What every one of those it was already left out, and no finding when one
  // of them was left out of the same.
  std::optional<Excluded> left;
  std::string old_text;
  for (const TestCall *absl_nonnull old : were) {
    Excluded excluded;
    if (auto had = old->attributes.find(attribute);
        had != old->attributes.end()) {
      ASSIGN_OR_RETURN(excluded,
                       judged.old_side.Read(judged.before, had->second, 0));
      old_text = judged.before.Source(
          {.begin = had->second.begin - 2, .end = had->second.end});
    }
    if (excluded == newly) return std::nullopt;
    if (!left) {
      left = std::move(excluded);
      continue;
    }
    absl::erase_if(*left, [&](const std::string &element) {
      return !excluded.contains(element);
    });
  }
  absl::erase_if(newly, [&](const std::string &element) {
    return left->contains(element);
  });
  if (newly.empty()) return std::nullopt;
  ASSIGN_OR_RETURN(bool nothing, CheckedNothing(judged, call, newly));
  if (nothing) return std::nullopt;
  Range written = {.begin = value->second.begin - 2, .end = value->second.end};
  return WeakensFinding{.kind = WeakensFindingKind::kChangedValue,
                        .file = std::string(judged.after.path()),
                        .line = judged.after.tokens()[written.begin].line,
                        .old_text = std::move(old_text),
                        .new_text = std::string(judged.after.Source(written))};
}

}  // namespace

absl::StatusOr<std::vector<WeakensFinding>> LeftOutFindings(
    const FileDiff &file, const absl::flat_hash_set<std::string> &macros,
    const WeakensConfig &config, ReadFile read) {
  std::vector<WeakensFinding> findings;
  Module before(file.path, file.old_contents);
  Module after(file.path, file.new_contents);
  std::vector<TestCall> old_calls = TestCalls(before, macros);
  Side old_side(read, ReadAt::kParent);
  Side new_side(read, ReadAt::kCommit);
  Judged judged = {.before = before,
                   .after = after,
                   .old_side = old_side,
                   .new_side = new_side,
                   .macros = macros,
                   .config = config,
                   .read = read};
  for (const TestCall &call : TestCalls(after, macros)) {
    std::vector<const TestCall *absl_nonnull> were = Were(call, old_calls);
    if (were.empty()) continue;
    for (std::string_view attribute :
         {"target_compatible_with", "exec_compatible_with"}) {
      ASSIGN_OR_RETURN(std::optional<WeakensFinding> finding,
                       Judge(judged, call, were, attribute));
      if (finding) findings.push_back(*std::move(finding));
    }
  }
  return findings;
}

}  // namespace groundrules
