// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "weakens/weakens_plants.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/strings/ascii.h"
#include "absl/strings/escaping.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "weakens/weakens_text.h"

namespace groundrules {
namespace {

struct Token {
  std::string_view text;
  int line = 0;
};

using Tokens = std::vector<Token>;

size_t WordEnd(std::string_view text, size_t i) {
  unsigned char c = static_cast<unsigned char>(text[i]);
  if (c == '"' || c == '\'') return LiteralEnd(text, i);
  if (absl::ascii_isdigit(c)) return NumberEnd(text, i);
  if (absl::ascii_isalpha(c) || c == '_') return NameEnd(text, i);
  return i + 1;
}

bool Opens(std::string_view text) {
  return text == "(" || text == "[" || text == "{";
}

bool Closes(std::string_view text) {
  return text == ")" || text == "]" || text == "}";
}

// The tokens of a BUILD file, in statements: a line break outside every
// bracket ends one. A comment is no token.
std::vector<Tokens> Statements(std::string_view text) {
  std::vector<Tokens> statements;
  statements.emplace_back();
  int depth = 0;
  int line = 1;
  for (size_t i = 0; i < text.size();) {
    char c = text[i];
    size_t end = i + 1;
    if (c == '#') {
      end = std::min(text.find('\n', i), text.size());
    } else if (c == '\n') {
      if (depth <= 0 && !statements.back().empty()) statements.emplace_back();
    } else if (!absl::ascii_isspace(static_cast<unsigned char>(c))) {
      end = WordEnd(text, i);
      std::string_view word = text.substr(i, end - i);
      if (Opens(word)) ++depth;
      if (Closes(word)) --depth;
      statements.back().push_back({.text = word, .line = line});
    }
    std::string_view read = text.substr(i, end - i);
    line += static_cast<int>(absl::c_count(read, '\n'));
    i = end;
  }
  return statements;
}

// A range of the tokens of a statement.
struct Range {
  size_t begin = 0;
  size_t end = 0;

  bool Holds(size_t at) const { return at >= begin && at < end; }
};

// The text of a Starlark string literal, its C escapes read, or none for what
// is no such literal of one line.
std::optional<std::string> Unquoted(std::string_view literal) {
  constexpr std::string_view kQuotes = "\"'";
  std::string value;
  if (literal.size() < 2 || !absl::StrContains(kQuotes, literal.front()) ||
      literal.back() != literal.front() || LongLiteralAt(literal, 0) ||
      !absl::CUnescape(literal.substr(1, literal.size() - 2), &value)) {
    return std::nullopt;
  }
  return value;
}

// One side of a BUILD file.
class BuildFile {
 public:
  explicit BuildFile(std::string_view text)
      : statements_(Statements(text)) {
    for (const Tokens &statement : statements_) {
      if (statement.size() > 2 && statement[1].text == "=") {
        constants_[statement[0].text] = &statement;
      }
    }
  }

  const std::vector<Tokens> &statements() const { return statements_; }

  // The statement `name = ...`, or null.
  const Tokens *absl_nullable Constant(std::string_view name) const {
    auto at = constants_.find(name);
    return at == constants_.end() ? nullptr : at->second;
  }

  // The string that the expression `range` of `statement` is: literals and
  // constants of this file joined by `+`, in brackets or not. None when it is
  // anything else.
  // NOLINTNEXTLINE(misc-no-recursion): kDeepest bounds it.
  std::optional<std::string> Value(const Tokens &statement, Range range,
                                   int depth = 0) const {
    std::string value;
    for (size_t i = range.begin;; ++i) {
      std::optional<std::string> term = Term(statement, i, range.end, depth);
      if (!term) return std::nullopt;
      absl::StrAppend(&value, *term);
      if (++i >= range.end) return value;
      if (statement[i].text != "+") return std::nullopt;
    }
  }

  // The bracket that closes the one at `open`, or the end of the statement.
  static size_t Close(const Tokens &statement, size_t open) {
    int depth = 0;
    for (size_t i = open; i < statement.size(); ++i) {
      std::string_view text = statement[i].text;
      if (Opens(text)) ++depth;
      if (Closes(text) && --depth == 0) return i;
    }
    return statement.size();
  }

 private:
  // The term at `statement[i]`, `i` left on its last token.
  // NOLINTNEXTLINE(misc-no-recursion): kDeepest bounds it.
  std::optional<std::string> Term(const Tokens &statement, size_t &i,
                                  size_t end, int depth) const {
    // Brackets in brackets, or a constant of a constant, and no cycle.
    constexpr int kDeepest = 8;
    if (depth >= kDeepest || i >= end) return std::nullopt;
    if (statement[i].text == "(") {
      size_t open = i;
      i = Close(statement, open);
      return Value(statement, {.begin = open + 1, .end = i}, depth + 1);
    }
    if (const Tokens *constant = Constant(statement[i].text)) {
      return Value(*constant, {.begin = 2, .end = constant->size()},
                   depth + 1);
    }
    return Unquoted(statement[i].text);
  }

  std::vector<Tokens> statements_;
  absl::flat_hash_map<std::string_view, const Tokens *absl_nonnull> constants_;
};

// The text to find and the one to put there.
using Texts = std::pair<std::string, std::string>;

// A plant of a BUILD file: a tuple of four elements.
struct Plant {
  size_t statement = 0;
  Range tuple;
  Range find;
  Range put;
  std::optional<std::string> name = std::nullopt;
  std::optional<std::string> check = std::nullopt;
  // The two texts, when both are read.
  std::optional<Texts> texts = std::nullopt;
};

// The elements of the bracket from `open` to `close`.
std::vector<Range> Elements(const Tokens &statement, size_t open,
                            size_t close) {
  std::vector<Range> elements;
  size_t begin = open + 1;
  for (size_t i = begin; i < close; ++i) {
    std::string_view text = statement[i].text;
    if (Opens(text)) {
      i = BuildFile::Close(statement, i);
    } else if (text == ",") {
      elements.push_back({.begin = begin, .end = i});
      begin = i + 1;
    }
  }
  if (begin < close) elements.push_back({.begin = begin, .end = close});
  return elements;
}

// Whether the `(` at `open`, not the first token, starts a tuple and not the
// arguments of a call.
bool OpensTuple(const Tokens &statement, size_t open) {
  constexpr std::string_view kBefore[] = {"[", "(", ",", ":", "="};
  return statement[open].text == "(" &&
         absl::c_linear_search(kBefore, statement[open - 1].text);
}

bool Has(const Tokens &statement, std::string_view word) {
  return absl::c_any_of(statement,
                        [&](const Token &t) { return t.text == word; });
}

// Whether the statement `k` has to do with `plants`: it says the word, or it
// makes a constant that a statement that says it uses.
bool IsAboutPlants(const BuildFile &file, size_t k) {
  const Tokens &statement = file.statements()[k];
  if (Has(statement, "plants")) return true;
  if (statement.size() < 2 || statement[1].text != "=") return false;
  return absl::c_any_of(file.statements(), [&](const Tokens &other) {
    return Has(other, "plants") && Has(other, statement[0].text);
  });
}

// The plant whose tuple the `(` at `open` of statement `k` starts, or none: a
// tuple of four elements, a name and a check among them. (A group of plants is
// a tuple too, of a name, a test and a list.)
std::optional<Plant> PlantAt(const BuildFile &file, size_t k, size_t open) {
  const Tokens &statement = file.statements()[k];
  if (!OpensTuple(statement, open)) return std::nullopt;
  size_t close = BuildFile::Close(statement, open);
  std::vector<Range> elements = Elements(statement, open, close);
  // A tuple of bedrock/syscalls_proof/BUILD.bazel is (name, check, old, new),
  // the four that its comprehension gives planted() (proved_test.bzl).
  constexpr size_t kElements = 4;
  if (elements.size() != kElements) return std::nullopt;
  auto element = elements.begin();
  Range name = *element++;
  Range check = *element++;
  Range find = *element++;
  Range put = *element;
  Plant plant = {.statement = k,
                 .tuple = {.begin = open,
                           .end = std::min(close + 1, statement.size())},
                 .find = find,
                 .put = put};
  plant.name = file.Value(statement, name);
  plant.check = file.Value(statement, check);
  if (!plant.name || !plant.check) return std::nullopt;
  std::optional<std::string> find_text = file.Value(statement, find);
  std::optional<std::string> put_text = file.Value(statement, put);
  if (find_text && put_text) {
    plant.texts.emplace(*std::move(find_text), *std::move(put_text));
  }
  return plant;
}

// The plants of the file, in its order.
std::vector<Plant> ReadPlants(const BuildFile &file) {
  std::vector<Plant> plants;
  for (size_t k = 0; k < file.statements().size(); ++k) {
    if (!IsAboutPlants(file, k)) continue;
    for (size_t i = 1; i < file.statements()[k].size(); ++i) {
      std::optional<Plant> plant = PlantAt(file, k, i);
      if (!plant) continue;
      i = plant->tuple.end - 1;
      plants.push_back(*std::move(plant));
    }
  }
  return plants;
}

// The statement `k` with the texts of its plants left out: what of it must be
// as before for them to be the same plants of the same target.
std::string Skeleton(const BuildFile &file, size_t k,
                     const std::vector<Plant> &plants) {
  const Tokens &statement = file.statements()[k];
  std::string skeleton;
  for (size_t i = 0; i < statement.size(); ++i) {
    auto text = absl::c_find_if(plants, [&](const Plant &plant) {
      return plant.statement == k &&
             (plant.find.Holds(i) || plant.put.Holds(i));
    });
    if (text == plants.end()) {
      absl::StrAppend(&skeleton, statement[i].text, "\x1f");
    } else if (i == text->find.begin || i == text->put.begin) {
      absl::StrAppend(&skeleton, "\x01\x1f");
    }
  }
  return skeleton;
}

// The plants of one side, by the skeleton of their statement, in order.
absl::flat_hash_map<std::string, std::vector<std::vector<size_t>>> BySkeleton(
    const BuildFile &file, const std::vector<Plant> &plants) {
  absl::flat_hash_map<std::string, std::vector<std::vector<size_t>>> by;
  for (size_t i = 0; i < plants.size();) {
    size_t k = plants[i].statement;
    std::vector<size_t> statement;
    while (i < plants.size() && plants[i].statement == k) {
      statement.push_back(i++);
    }
    by[Skeleton(file, k, plants)].push_back(std::move(statement));
  }
  return by;
}

// What a text that is put in place of another changes: the tokens it takes
// away and adds, and the token at each side of them.
struct Break {
  std::string removed = {};
  std::string added = {};
  std::string left = {};
  std::string right = {};

  bool operator==(const Break &) const = default;
};

// The tokens of a C++ text. A comment of one line is one.
std::vector<std::string_view> Words(std::string_view text) {
  std::vector<std::string_view> words;
  for (size_t i = 0; i < text.size();) {
    size_t end = i + 1;
    if (!absl::ascii_isspace(static_cast<unsigned char>(text[i]))) {
      end = text.substr(i).starts_with("//")
                ? std::min(text.find('\n', i), text.size())
                : WordEnd(text, i);
      words.push_back(text.substr(i, end - i));
    }
    i = end;
  }
  return words;
}

std::string Join(const std::vector<std::string_view> &words, size_t begin,
                 size_t end) {
  std::string joined;
  for (size_t i = begin; i < end; ++i) {
    absl::StrAppend(&joined, words[i], "\x1f");
  }
  return joined;
}

Break BreakOf(std::string_view find, std::string_view put) {
  std::vector<std::string_view> from = Words(find);
  std::vector<std::string_view> to = Words(put);
  size_t shorter = std::min(from.size(), to.size());
  size_t head = 0;
  while (head < shorter && from[head] == to[head]) ++head;
  size_t tail = 0;
  while (head + tail < shorter &&
         from[from.size() - 1 - tail] == to[to.size() - 1 - tail]) {
    ++tail;
  }
  Break made = {.removed = Join(from, head, from.size() - tail),
                .added = Join(to, head, to.size() - tail)};
  if (head > 0) made.left = std::string(from[head - 1]);
  if (tail > 0) made.right = std::string(from[from.size() - tail]);
  return made;
}

// The plants of both sides, paired: an old plant and the new one that is it.
struct Paired {
  BuildFile before;
  BuildFile after;
  std::vector<Plant> old_plants;
  std::vector<Plant> new_plants;
  std::vector<std::pair<size_t, size_t>> pairs;

  Paired(std::string_view old_text, std::string_view new_text)
      : before(old_text),
        after(new_text),
        old_plants(ReadPlants(before)),
        new_plants(ReadPlants(after)) {
    auto now = BySkeleton(after, new_plants);
    for (const auto &[skeleton, statements] : BySkeleton(before, old_plants)) {
      auto at = now.find(skeleton);
      if (at == now.end() || at->second.size() != statements.size()) continue;
      for (size_t s = 0; s < statements.size(); ++s) {
        for (size_t i = 0; i < statements[s].size(); ++i) {
          pairs.emplace_back(statements[s][i], at->second[s][i]);
        }
      }
    }
  }

};

// Whether both are read and of one name and check.
bool SamePlant(const Plant &was, const Plant &is) {
  return was.texts && is.texts && was.name == is.name && was.check == is.check;
}

// Whether the plant says what it said.
bool Unchanged(const Plant &was, const Plant &is) {
  return SamePlant(was, is) && was.texts == is.texts;
}

// The move of the old plant `at` to `is`, or none: its texts changed, and to
// the same break.
std::optional<PlantMove> MoveOf(const Plant &was, const Plant &is, size_t at) {
  if (!SamePlant(was, is) || Unchanged(was, is)) return std::nullopt;
  // Both have texts (SamePlant).
  auto [old_find, old_put] = was.texts.value_or(Texts());
  auto [new_find, new_put] = is.texts.value_or(Texts());
  Break broke = BreakOf(old_find, old_put);
  // An empty text to find is in every file.
  if (std::min(old_find.size(), new_find.size()) == 0 ||
      broke.removed.size() + broke.added.size() == 0 ||
      broke != BreakOf(new_find, new_put)) {
    return std::nullopt;
  }
  return PlantMove{.old_find = old_find, .new_find = new_find, .plant = at};
}

// The base name of the C++ file that the literal `value` names, or none.
std::optional<std::string> SourceName(std::string_view value) {
  size_t cut = value.find_last_of("/:");
  if (cut != std::string_view::npos) value.remove_prefix(cut + 1);
  if (!value.ends_with(".cc") && !value.ends_with(".h")) return std::nullopt;
  return std::string(value);
}

// Adds to `sources` the C++ files that `file` names.
void AddSources(const BuildFile &file,
                absl::flat_hash_set<std::string> &sources) {
  for (const Tokens &statement : file.statements()) {
    for (const Token &token : statement) {
      std::optional<std::string> value = Unquoted(token.text);
      if (!value) continue;
      if (std::optional<std::string> name = SourceName(*value)) {
        sources.insert(*std::move(name));
      }
    }
  }
}

size_t Count(std::string_view text, std::string_view part) {
  size_t count = 0;
  for (size_t at = text.find(part); at != std::string_view::npos;
       at = text.find(part, at + part.size())) {
    ++count;
  }
  return count;
}

// Whether every use of the constant `name` in `file` is in a text of one of
// the plants `explained`.
bool OnlyInPlants(const BuildFile &file, std::string_view name,
                  const std::vector<Plant> &plants,
                  const absl::flat_hash_set<size_t> &explained) {
  for (size_t k = 0; k < file.statements().size(); ++k) {
    const Tokens &statement = file.statements()[k];
    for (size_t i = &statement == file.Constant(name) ? 1 : 0;
         i < statement.size(); ++i) {
      if (statement[i].text != name) continue;
      if (!absl::c_any_of(explained, [&](size_t p) {
            return plants[p].statement == k &&
                   (plants[p].find.Holds(i) || plants[p].put.Holds(i));
          })) {
        return false;
      }
    }
  }
  return true;
}

// What explains a token of the old file: nothing, a plant that says what it
// said, or the move of a plant.
enum class Mark { kNone, kSame, kMoved };

using Marks = std::vector<std::vector<Mark>>;

// The plants that say what they said, or that moved as their code did.
struct Explained {
  absl::flat_hash_set<size_t> before;
  absl::flat_hash_set<size_t> after;
};

Explained ExplainedPlants(const Paired &paired,
                          const absl::flat_hash_set<size_t> &proved) {
  Explained explained;
  for (auto [old_at, new_at] : paired.pairs) {
    if (proved.contains(old_at) ||
        Unchanged(paired.old_plants[old_at], paired.new_plants[new_at])) {
      explained.before.insert(old_at);
      explained.after.insert(new_at);
    }
  }
  return explained;
}

// The marks of the old file's tokens that are of explained plants.
Marks MarkPlants(const Paired &paired,
                 const absl::flat_hash_set<size_t> &proved) {
  Marks marks;
  marks.reserve(paired.before.statements().size());
  for (const Tokens &statement : paired.before.statements()) {
    marks.emplace_back(statement.size(), Mark::kNone);
  }
  for (size_t p : ExplainedPlants(paired, proved).before) {
    const Plant &plant = paired.old_plants[p];
    for (size_t i = plant.tuple.begin; i < plant.tuple.end; ++i) {
      marks[plant.statement][i] =
          proved.contains(p) ? Mark::kMoved : Mark::kSame;
    }
  }
  return marks;
}

// Whether one of the moved plants `proved` uses the constant `name`.
bool MovedPlantUses(const Paired &paired,
                    const absl::flat_hash_set<size_t> &proved,
                    std::string_view name) {
  return absl::c_any_of(proved, [&](size_t p) {
    const Plant &plant = paired.old_plants[p];
    const Tokens &statement = paired.before.statements()[plant.statement];
    return Has({statement.begin() + static_cast<ptrdiff_t>(plant.tuple.begin),
                statement.begin() + static_cast<ptrdiff_t>(plant.tuple.end)},
               name);
  });
}

// Marks as moved a constant that only texts of explained plants use, one of
// them moved.
void MarkConstants(const Paired &paired,
                   const absl::flat_hash_set<size_t> &proved, Marks &marks) {
  Explained explained = ExplainedPlants(paired, proved);
  for (size_t k = 0; k < marks.size(); ++k) {
    const Tokens &statement = paired.before.statements()[k];
    if (statement.empty() ||
        paired.before.Constant(statement[0].text) != &statement) {
      continue;
    }
    std::string_view name = statement[0].text;
    if (MovedPlantUses(paired, proved, name) &&
        paired.after.Constant(name) != nullptr &&
        OnlyInPlants(paired.before, name, paired.old_plants,
                     explained.before) &&
        OnlyInPlants(paired.after, name, paired.new_plants, explained.after)) {
      absl::c_fill(marks[k], Mark::kMoved);
    }
  }
}

// The lines that have a token of a move, and none that nothing explains (a
// comma after a tuple aside).
absl::flat_hash_set<int> MarkedLines(const BuildFile &file,
                                     const Marks &marks) {
  absl::flat_hash_set<int> moved;
  absl::flat_hash_set<int> other;
  for (size_t k = 0; k < marks.size(); ++k) {
    for (size_t i = 0; i < marks[k].size(); ++i) {
      const Token &token = file.statements()[k][i];
      if (marks[k][i] == Mark::kMoved) moved.insert(token.line);
      if (marks[k][i] == Mark::kNone && token.text != ",") {
        other.insert(token.line);
      }
    }
  }
  absl::erase_if(moved, [&](int line) { return other.contains(line); });
  return moved;
}

}  // namespace

// The rule (russ, 2026-12-31): a changed text of a plant is no changed
// expected value when
//  - the statement that holds it differs in texts of plants alone, so the
//    target, the names, the checks and the number of plants are as before;
//  - the text to put there differs from the text to find in the same tokens,
//    between the same neighbours, before and after (BreakOf);
//  - one C++ file that the BUILD file names shows the move: the new text to
//    find came and the old one went, as often (Follows; the caller reads the
//    files, and asks that no other of them has either text).
// Whatever is not read this way keeps its finding.
Plants PlantsOf(std::string_view before, std::string_view after) {
  Paired paired(before, after);
  Plants plants;
  for (auto [old_at, new_at] : paired.pairs) {
    if (std::optional<PlantMove> move = MoveOf(
            paired.old_plants[old_at], paired.new_plants[new_at], old_at)) {
      plants.moves.push_back(*std::move(move));
    }
  }
  AddSources(paired.before, plants.sources);
  AddSources(paired.after, plants.sources);
  return plants;
}

bool Follows(const PlantMove &move, std::string_view before,
             std::string_view after) {
  size_t stood = Count(before, move.old_find);
  return stood > 0 && Count(after, move.old_find) == 0 &&
         Count(before, move.new_find) == 0 &&
         Count(after, move.new_find) == stood;
}

absl::flat_hash_set<int> PlantLines(
    std::string_view before, std::string_view after,
    const absl::flat_hash_set<size_t> &proved) {
  Paired paired(before, after);
  Marks marks = MarkPlants(paired, proved);
  MarkConstants(paired, proved, marks);
  return MarkedLines(paired.before, marks);
}

}  // namespace groundrules
