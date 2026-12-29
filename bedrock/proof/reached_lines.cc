// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/reached_lines.h"

#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/attributes.h"
#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

// What the text of a check begins with, before the line's place.
constexpr std::string_view kCheck = "proof-ran-";

// A node of the debug information: the places of what it names, by number.
struct Node {
  // Of a DIFile.
  std::string path;
  int line = 0;
  std::optional<int> file;
  std::optional<int> scope;
  std::optional<int> inlined_at;
};

std::optional<int> Reference(std::string_view fields, const RE2 &pattern) {
  int number = 0;
  if (!RE2::PartialMatch(fields, pattern, &number)) return std::nullopt;
  return number;
}

// The debug information of a module, and the lines that it names.
class Places {
 public:
  Places(std::string_view module,
         std::string_view files ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : files_(files) {
    static const absl::NoDestructor<RE2> kNode(
        R"(^!([0-9]+) = (?:distinct )?!DI([A-Za-z]+)\((.*)\)$)");
    for (std::string_view line : absl::StrSplit(module, '\n')) {
      int number = 0;
      std::string_view kind;
      std::string_view fields;
      if (!RE2::FullMatch(line, *kNode, &number, &kind, &fields)) continue;
      nodes_[number] = Read(kind, fields);
    }
  }

  bool Has(int number) const { return nodes_.contains(number); }
  bool empty() const { return nodes_.empty(); }

  // The FILE:LINE of `location` and of each call that it was inlined at, of
  // those in the files that are asked for.
  std::vector<std::string> LinesOf(int location) const {
    std::vector<std::string> lines;
    std::optional<int> at = location;
    while (at.has_value()) {
      auto node = nodes_.find(*at);
      if (node == nodes_.end()) break;
      std::string path = PathOf(node->second.scope);
      if (node->second.line != 0 && !path.empty() &&
          absl::StartsWith(path, files_)) {
        lines.push_back(absl::StrCat(path, ":", node->second.line));
      }
      at = node->second.inlined_at;
    }
    return lines;
  }

 private:
  static Node Read(std::string_view kind, std::string_view fields) {
    static const absl::NoDestructor<RE2> kPath(R"re(^filename: "([^"]*)")re");
    static const absl::NoDestructor<RE2> kLine(R"((?:^|, )line: ([0-9]+))");
    static const absl::NoDestructor<RE2> kFile(R"((?:^|, )file: !([0-9]+))");
    static const absl::NoDestructor<RE2> kScope(R"((?:^|, )scope: !([0-9]+))");
    static const absl::NoDestructor<RE2> kInlinedAt(
        R"((?:^|, )inlinedAt: !([0-9]+))");
    Node node;
    if (kind == "File") {
      RE2::PartialMatch(fields, *kPath, &node.path);
      return node;
    }
    node.line = Reference(fields, *kLine).value_or(0);
    node.file = Reference(fields, *kFile);
    node.scope = Reference(fields, *kScope);
    node.inlined_at = Reference(fields, *kInlinedAt);
    return node;
  }

  // The file of the nearest scope that names one.
  std::string PathOf(std::optional<int> scope) const {
    while (scope.has_value()) {
      auto node = nodes_.find(*scope);
      if (node == nodes_.end()) break;
      if (node->second.file.has_value()) {
        auto file = nodes_.find(*node->second.file);
        return file == nodes_.end() ? "" : file->second.path;
      }
      scope = node->second.scope;
    }
    return "";
  }

  std::string_view files_;
  absl::flat_hash_map<int, Node> nodes_;
};

// The number of the location of an instruction whose text ends on `line`.
std::optional<int> LocationOf(std::string_view line) {
  static const absl::NoDestructor<RE2> kLocation(R"(, !dbg !([0-9]+))");
  return Reference(line, *kLocation);
}

// Writes a module's text anew, one line after another.
class Prober {
 public:
  Prober(const Places &places ABSL_ATTRIBUTE_LIFETIME_BOUND,
         std::span<const std::string> ends)
      : places_(places) {
    for (std::string_view end : ends) {
      not_returned_.insert(absl::StrCat(" @", end, "("));
    }
    ends_.assign(not_returned_.begin(), not_returned_.end());
  }

  void Add(std::string_view line) {
    if (IsDebugOnly(line)) return;
    if (in_function_ && IsOwnCheck(line)) return;
    if (absl::StartsWith(line, "define ") || StartsBlock(line)) {
      in_function_ = true;
      if (absl::StartsWith(line, "define ")) {
        in_end_ = EndOf(line);
      }
      in_block_.clear();
      after_last_call_ = false;
    }
    if (line == "}") in_function_ = false;
    if (StartsInstruction(line)) instruction_ = made_.size();
    if (in_function_ && absl::StartsWith(line, "  ")) Probe(line);
    declares_value_ = declares_value_ || Declares(line, "@crucible_int8_t(");
    declares_check_ = declares_check_ || Declares(line, "@crucible_assert(");
    made_.push_back(WithoutPlaces(line));
  }

  absl::StatusOr<ProbedModule> Finish() && {
    if (!not_returned_.empty()) {
      return InvalidArgumentErrorBuilder()
             << "no function" << *not_returned_.begin()
             << ") returns, where the checks belong";
    }
    // From the last on, so that the places of the others stay.
    for (size_t place : returns_ | std::views::reverse) {
      made_[place] = absl::StrCat(ChecksAt(place), made_[place]);
    }
    if (!declares_value_) {
      made_.emplace_back("declare signext i8 @crucible_int8_t(ptr)");
    }
    if (!declares_check_) {
      made_.emplace_back("declare void @crucible_assert(i8 zeroext, ptr, i32)");
    }
    for (size_t i = 0; i < lines_.size(); ++i) {
      std::string text = absl::StrCat(kCheck, i);
      made_.push_back(absl::StrFormat(
          R"(@proof_ran_%d = private constant [%d x i8] c"%s\00")", i,
          text.size() + 1, text));
      made_.push_back(
          absl::StrFormat("@proof_ran_%d.flag = internal global i8 0", i));
    }
    made_.emplace_back();
    return ProbedModule{.text = absl::StrJoin(made_, "\n"),
                        .lines = std::move(lines_)};
  }

 private:
  // Which of the ends the function is whose text begins with `line`; "" if
  // none.
  std::string EndOf(std::string_view line) const {
    auto end = absl::c_find_if(ends_, [&](std::string_view name) {
      return absl::StrContains(line, name);
    });
    return end == ends_.end() ? "" : *end;
  }

  static bool IsDebugOnly(std::string_view line) {
    static const absl::NoDestructor<RE2> kNode(
        R"(^![0-9]+ = (?:distinct )?!DI[A-Za-z]+\(.*)");
    return absl::StartsWith(line, "!llvm.dbg.cu = ") ||
           RE2::FullMatch(line, *kNode);
  }

  static bool IsOwnCheck(std::string_view line) {
    static const absl::NoDestructor<RE2> kOwn(
        R"(^  (?:tail )?call void @crucible_assert\(.*)");
    return RE2::FullMatch(line, *kOwn);
  }

  static bool Declares(std::string_view line, std::string_view function) {
    return absl::StartsWith(line, "declare ") &&
           absl::StrContains(line, function);
  }

  // A block starts at its label, the only text in a function that is not
  // indented.
  bool StartsBlock(std::string_view line) const {
    return in_function_ && !line.empty() && line.front() != ' ' && line != "}";
  }

  // An instruction is indented by two; what goes on with it in the next lines
  // (a switch, an invoke) by more, but for the switch's last bracket.
  bool StartsInstruction(std::string_view line) const {
    constexpr size_t kIndent = 2;
    return in_function_ && line.size() > kIndent &&
           absl::StartsWith(line, "  ") && line[kIndent] != ' ' &&
           line[kIndent] != ']';
  }

  // What stands before a return of an end, whose place makes its names its
  // own: for each line a check of a new value if the line was run.
  std::string ChecksAt(size_t place) const {
    std::string checks;
    for (size_t i = 0; i < lines_.size(); ++i) {
      std::string name = absl::StrCat("%proof_ran.", place, ".", i);
      std::string text = absl::StrCat("@proof_ran_", i);
      absl::StrAppend(
          &checks, "  ", name, " = load i8, ptr ", text, ".flag\n",  //
          "  ", name, ".not = icmp eq i8 ", name, ", 0\n",           //
          "  ", name, ".any = call signext i8 @crucible_int8_t(ptr ", text,
          ")\n",  //
          "  ", name, ".checked = select i1 ", name, ".not, i8 1, i8 ", name,
          ".any\n",  //
          "  call void @crucible_assert(i8 zeroext ", name, ".checked, ptr ",
          text, ", i32 0)\n");
    }
    return checks;
  }

  // Sets the flags of the lines that this block has not met, before the
  // instruction that ends with `line`. Nothing may stand between those that
  // begin a block, or between a last call and its return.
  void Probe(std::string_view line) {
    std::optional<int> location = LocationOf(line);
    std::string_view begins = instruction_ < made_.size()
                                  ? std::string_view(made_[instruction_])
                                  : line;
    bool held = after_last_call_ || absl::StrContains(begins, " = phi ") ||
                absl::StrContains(begins, " = landingpad ");
    after_last_call_ = absl::StrContains(begins, "musttail call ");
    if (held) return;
    bool returns = !in_end_.empty() && absl::StartsWith(begins, "  ret ");
    std::vector<std::string> flags;
    if (location.has_value()) flags = FlagsAt(*location);
    made_.insert(made_.begin() + static_cast<std::ptrdiff_t>(instruction_),
                 flags.begin(), flags.end());
    instruction_ += flags.size();
    if (!returns) return;
    returns_.push_back(instruction_);
    not_returned_.erase(in_end_);
  }

  std::vector<std::string> FlagsAt(int location) {
    std::vector<std::string> flags;
    for (std::string &reached : places_.LinesOf(location)) {
      if (!in_block_.insert(reached).second) continue;
      auto [number, is_new] = numbers_.try_emplace(reached, lines_.size());
      if (is_new) lines_.push_back(std::move(reached));
      flags.push_back(absl::StrFormat("  store i8 1, ptr @proof_ran_%d.flag",
                                      number->second));
    }
    return flags;
  }

  // Without what names a place in the source, which is gone.
  std::string WithoutPlaces(std::string_view line) const {
    static const absl::NoDestructor<RE2> kPlace(
        R"(,? !(?:dbg|heapallocsite) ![0-9]+)");
    static const absl::NoDestructor<RE2> kTuple(
        R"(^(![0-9]+ = (?:distinct )?!\{)(.*)\}$)");
    std::string made(line);
    std::string begins;
    std::string_view nodes;
    if (!RE2::FullMatch(line, *kTuple, &begins, &nodes)) {
      RE2::GlobalReplace(&made, *kPlace, "");
      return made;
    }
    std::vector<std::string_view> kept;
    for (std::string_view node : absl::StrSplit(nodes, ", ")) {
      int number = 0;
      bool is_place = absl::StartsWith(node, "!") &&
                      absl::SimpleAtoi(node.substr(1), &number) &&
                      places_.Has(number);
      if (!is_place) kept.push_back(node);
    }
    return absl::StrCat(begins, absl::StrJoin(kept, ", "), "}");
  }

  const Places &places_;
  // How the text names the functions whose returns end a run, those of them
  // that have not returned yet, and the one that is being read.
  std::vector<std::string> ends_;
  absl::btree_set<std::string> not_returned_;
  std::string in_end_;
  // Where in `made_` their returns are.
  std::vector<size_t> returns_;
  std::vector<std::string> made_;
  // Where in `made_` the instruction starts whose text is being read.
  size_t instruction_ = 0;
  bool in_function_ = false;
  bool after_last_call_ = false;
  bool declares_value_ = false;
  bool declares_check_ = false;
  // The lines whose flags the block sets.
  absl::flat_hash_set<std::string> in_block_;
  // The lines, each with its number.
  absl::flat_hash_map<std::string, size_t> numbers_;
  std::vector<std::string> lines_;
};

}  // namespace

absl::StatusOr<ProbedModule> ProbeLines(std::string_view module,
                                        std::string_view files,
                                        std::span<const std::string> ends) {
  Places places(module, files);
  if (places.empty()) {
    return InvalidArgumentErrorBuilder()
           << "the module names no line of a source; fix: compile it with "
              "-gline-tables-only";
  }
  Prober prober(places, ends);
  for (std::string_view line : absl::StrSplit(module, '\n')) prober.Add(line);
  return std::move(prober).Finish();
}

absl::StatusOr<std::string> ReachedLines(
    std::string_view crux_output, const std::vector<std::string> &lines) {
  static const absl::NoDestructor<RE2> kEnded(
      R"((?m)^\[Crux\] Overall status: (?:Valid|Invalid)\.$)");
  static const absl::NoDestructor<RE2> kReached(absl::StrCat(
      R"((?m)^\[Crux\] Found counterexample for verification goal\n)",
      R"(\[Crux\]   )", kCheck, "([0-9]+):0:0: error: "));
  if (!RE2::PartialMatch(crux_output, *kEnded)) {
    return InvalidArgumentErrorBuilder()
           << "crux-llvm came to no end: " << crux_output;
  }
  // By file and number: as text, line 10 is before line 9.
  absl::btree_map<std::pair<std::string, int>, bool> reached;
  std::vector<std::pair<std::string, int>> places;
  for (std::string_view line : lines) {
    std::pair<std::string_view, std::string_view> parts =
        absl::StrSplit(line, ':');
    int number = 0;
    if (!absl::SimpleAtoi(parts.second, &number)) {
      return InvalidArgumentErrorBuilder() << "no FILE:LINE: " << line;
    }
    places.emplace_back(parts.first, number);
    reached[places.back()] = false;
  }
  size_t place = 0;
  while (RE2::FindAndConsume(&crux_output, *kReached, &place)) {
    if (place >= places.size()) {
      return InvalidArgumentErrorBuilder()
             << "no line has the number " << place << " of a check";
    }
    reached[places[place]] = true;
  }
  std::string report;
  for (const auto &[line, is_reached] : reached) {
    absl::StrAppend(&report, is_reached ? "reached " : "missed ", line.first,
                    ":", line.second, "\n");
  }
  return report;
}

std::string ReachedByAny(const std::vector<std::string> &reports) {
  absl::btree_set<std::string_view> reached;
  for (std::string_view report : reports) {
    for (std::string_view line : absl::StrSplit(report, '\n')) {
      if (line.starts_with("reached ")) reached.insert(line);
    }
  }
  std::string lines;
  for (std::string_view line : reached) absl::StrAppend(&lines, line, "\n");
  return lines;
}

}  // namespace bedrock
