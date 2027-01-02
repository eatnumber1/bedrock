// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/redundant_tests/switched_mistakes.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/strip.h"
#include "re2/re2.h"
#include "tools/style/cxx_text.h"

namespace bedrock {
namespace {

// Bytes of the file.
struct Extent {
  size_t start = 0;
  size_t end = 0;
};

const RE2 &Comparison() {
  static const absl::NoDestructor<RE2> kComparison(
      R"re(((?:[^<>;{}]|->)*\s)([<>])(=?)(\s(?:[^<>;{}]|->)*))re");
  return *kComparison;
}

// The mistakes of one file, as they are found.
class Finder {
 public:
  explicit Finder(std::string_view text)
      : text_(text),
        code_(dcfs::CodeText(text)),
        literals_(dcfs::WithoutComments(text)) {}

  std::vector<SwitchedMistake> Find() && {
    FindConditions();
    FindChoices();
    FindLoops();
    FindReturns();
    FindAssigned();
    FindStatements();
    FindNumbers();
    FindLiterals();
    FindFlags();
    absl::c_stable_sort(found_,
                        [](const SwitchedMistake &a, const SwitchedMistake &b) {
                          return a.start < b.start;
                        });
    return std::move(found_);
  }

 private:
  std::string_view TextOf(Extent extent) const {
    return std::string_view(code_).substr(extent.start,
                                          extent.end - extent.start);
  }

  Extent ExtentOf(std::string_view part) const {
    auto start = static_cast<size_t>(part.data() - code_.data());
    return {.start = start, .end = start + part.size()};
  }

  int LineOf(size_t offset) const {
    return static_cast<int>(
               absl::c_count(std::string_view(code_).substr(0, offset), '\n')) +
           1;
  }

  void Add(MistakeKind kind, Extent extent) {
    found_.push_back({.kind = kind,
                      .start = extent.start,
                      .end = extent.end,
                      .first_line = LineOf(extent.start),
                      .last_line = LineOf(extent.end)});
  }

  void FindConditions() {
    static const absl::NoDestructor<RE2> kCondition(R"(\b(if|while)\s*(\())");
    // `if (T x = f())`.
    static const absl::NoDestructor<RE2> kDeclares(R"([^=!<>]=[^=])");
    std::string_view rest = code_;
    std::string_view word;
    std::string_view bracket;
    while (RE2::FindAndConsume(&rest, *kCondition, &word, &bracket)) {
      size_t open = ExtentOf(bracket).start;
      std::optional<size_t> close = dcfs::ClosingOffset(code_, open, '(', ')');
      if (!close.has_value()) return;
      Extent condition = {.start = open + 1, .end = *close};
      // `if (T x = f(); x)`.
      if (size_t semicolon = TextOf(condition).rfind(';');
          semicolon != std::string_view::npos) {
        condition.start += semicolon + 1;
      }
      if (RE2::PartialMatch(TextOf(condition), *kDeclares)) continue;
      Add(MistakeKind::kNever, condition);
      // A loop that never ends says nothing.
      if (word == "if") Add(MistakeKind::kAlways, condition);
      FindOperands(condition);
    }
  }

  // What is before the `?` of `a ? b : c`.
  void FindChoices() {
    std::string_view code = code_;
    for (size_t sign = code.find(" ? "); sign != std::string_view::npos;
         sign = code.find(" ? ", sign + 1)) {
      // The sign may be on the next line.
      size_t end =
          absl::StripTrailingAsciiWhitespace(code.substr(0, sign)).size();
      Extent condition = {.start = StartOfOperand(end), .end = end};
      Add(MistakeKind::kNever, condition);
      Add(MistakeKind::kAlways, condition);
    }
  }

  // Where the expression that ends at `end` starts.
  size_t StartOfOperand(size_t end) const {
    static const absl::NoDestructor<RE2> kBefore(
        R"((?s)(?:.*[^:=!<>](?::|=|<<)|.*\breturn)\s)");
    int depth = 0;
    size_t start = end;
    for (; start > 0; --start) {
      char sign = code_[start - 1];
      if (absl::StrContains(")]", sign)) ++depth;
      if (absl::StrContains("([", sign) && --depth < 0) break;
      if (depth == 0 && absl::StrContains(",;{}?", sign)) break;
    }
    std::string_view before = TextOf({.start = start, .end = end});
    std::string_view expression = before;
    RE2::Consume(&expression, *kBefore);
    return start + (before.size() - expression.size());
  }

  // The operands of a chain, and the operator between them: none if the chain
  // is one operand.
  struct Chain {
    std::vector<Extent> operands = {};
    std::string_view joined_by = {};
  };

  // No value for a chain with both && and ||, whose operands are not all of one
  // operator.
  std::optional<Chain> Split(Extent chain) const {
    std::string_view text = TextOf(chain);
    Chain split;
    size_t begin = 0;
    int depth = 0;
    for (size_t at = 0; at < text.size(); ++at) {
      if (absl::StrContains("([{", text[at])) ++depth;
      if (absl::StrContains(")]}", text[at])) --depth;
      std::string_view sign = text.substr(at, 2);
      if (depth != 0 || (sign != "&&" && sign != "||")) continue;
      if (!split.joined_by.empty() && sign != split.joined_by) return {};
      split.joined_by = sign;
      split.operands.push_back(
          {.start = chain.start + begin, .end = chain.start + at});
      begin = at + sign.size();
      ++at;
    }
    split.operands.push_back({.start = chain.start + begin, .end = chain.end});
    return split;
  }

  // Each operand of a chain of && or of ||, and what it compares.
  void FindOperands(Extent chain) {
    std::optional<Chain> split = Split(chain);
    if (!split) return;
    for (Extent operand : split->operands) {
      if (!split->joined_by.empty()) {
        Add(split->joined_by == "&&" ? MistakeKind::kAlways
                                     : MistakeKind::kNever,
            operand);
      }
      FindBoundary(operand);
    }
  }

  // `a < b` and the like. A template's brackets have no space before them.
  void FindBoundary(Extent comparison) {
    // The switch repeats it on one line, which a comment would not end.
    if (!absl::StrContains(
            text_.substr(comparison.start, comparison.end - comparison.start),
            "//") &&
        RE2::FullMatch(TextOf(comparison), Comparison())) {
      Add(MistakeKind::kBoundary, comparison);
    }
  }

  // `while (a) `, and `for (a : b) `, whose body the switch goes before.
  void FindLoops() {
    static const absl::NoDestructor<RE2> kLoop(R"(\b(for|while)\s*(\())");
    static const absl::NoDestructor<RE2> kOverRange(
        R"(^[^;?]*[^:]:[^:][^;]*$)");
    std::string_view rest = code_;
    std::string_view word;
    std::string_view bracket;
    while (RE2::FindAndConsume(&rest, *kLoop, &word, &bracket)) {
      size_t open = ExtentOf(bracket).start;
      std::optional<size_t> close = dcfs::ClosingOffset(code_, open, '(', ')');
      if (!close.has_value()) return;
      Extent header = {.start = ExtentOf(word).start, .end = *close + 1};
      Extent inside = {.start = open + 1, .end = *close};
      std::string_view behind = absl::StripLeadingAsciiWhitespace(
          std::string_view(code_).substr(header.end));
      // `do {} while (a);`.
      if (behind.starts_with(';')) continue;
      if (word == "while") {
        Add(MistakeKind::kOnce, header);
      } else if (RE2::PartialMatch(TextOf(inside), *kOverRange)) {
        Add(MistakeKind::kOnce, header);
        Add(MistakeKind::kNotFirst, header);
      }
    }
  }

  void FindReturns() {
    // With what is in a pair of braces.
    static const absl::NoDestructor<RE2> kStatement(
        R"(\b(return\s+(?:[^;{}]|\{[^;{}]*\})+;))");
    static const absl::NoDestructor<RE2> kSimple(
        R"(return\s+(?:\{\}|true|false|0|nullptr|std::nullopt);)");
    std::string_view all = code_;
    std::string_view statement;
    while (RE2::FindAndConsume(&all, *kStatement, &statement)) {
      if (RE2::FullMatch(statement, *kSimple)) continue;
      Add(MistakeKind::kDefault, ExtentOf(statement));
    }
    static const absl::NoDestructor<RE2> kReturn(R"(\breturn\s+([^;{]+);)");
    static const absl::NoDestructor<RE2> kIsBool(
        R"(^!|&&|\|\||[=!]=|\s[<>]=?\s|^(?:true|false)$)");
    std::string_view rest = code_;
    std::string_view returned;
    while (RE2::FindAndConsume(&rest, *kReturn, &returned)) {
      // `a == b ? c : d` need not be one.
      if (!RE2::PartialMatch(returned, *kIsBool) ||
          absl::StrContains(returned, '?')) {
        continue;
      }
      Add(MistakeKind::kNegated, ExtentOf(returned));
      FindOperands(ExtentOf(returned));
    }
  }

  // The operands of what a variable gets: `a = b && c;`.
  void FindAssigned() {
    static const absl::NoDestructor<RE2> kAssigns(R"(\s[-+|&]?=(\s))");
    std::string_view rest = code_;
    std::string_view space;
    while (RE2::FindAndConsume(&rest, *kAssigns, &space)) {
      size_t start = ExtentOf(space).end;
      std::optional<Extent> value = ValueFrom(start);
      if (!value || InConstant(start)) continue;
      std::optional<Chain> split = Split(*value);
      // `using A = B &&;` has nothing behind the sign.
      if (!split || split->joined_by.empty() ||
          absl::StripAsciiWhitespace(TextOf(split->operands.back())).empty()) {
        continue;
      }
      FindOperands(*value);
    }
  }

  // What is from `start` to the end of the value: a `;`, a `,` or the bracket
  // around it. None if it is a choice.
  std::optional<Extent> ValueFrom(size_t start) const {
    // `F<A, B>`.
    static const absl::NoDestructor<RE2> kInTemplate(R"(\w<[^<>]*$)");
    int depth = 0;
    for (size_t at = start; at < code_.size(); ++at) {
      char sign = code_[at];
      if (absl::StrContains("([{", sign)) ++depth;
      if (absl::StrContains(")]}", sign)) --depth;
      if (depth == 0 && sign == '?') break;
      Extent value = {.start = start, .end = at};
      bool ends = depth < 0 || (depth == 0 && absl::StrContains(";,", sign));
      if (ends &&
          (sign != ',' || !RE2::PartialMatch(TextOf(value), *kInTemplate))) {
        return value;
      }
    }
    return std::nullopt;
  }

  // Calls, assignments and steps that are a statement of their own.
  void FindStatements() {
    static const absl::NoDestructor<RE2> kStatement(
        R"((?m)^\s*((?:\w+(?:\.|->|::))*[a-z]\w*(?:\([^;{}]*\)|)"
        R"((?:(?:\.|->)\w+|\[[^;\[\]]*\])*\s*[-+|]?=\s*[^;={}][^;{}]*);)"
        R"(|(?:\w+(?:\.|->|::))*[A-Z]\w*\([^;{}]*\);|(?:\+\+|--)[\w.]+;)"
        R"(|continue;|break;))");
    static const absl::NoDestructor<RE2> kNoStatement(
        R"(^(?:return|if|while|for|switch|using|static|case|else)\b)"
        // It declares a name for what follows.
        R"(|^\w*ASSIGN_OR_RETURN)");
    std::string_view rest = code_;
    std::string_view statement;
    while (RE2::FindAndConsume(&rest, *kStatement, &statement)) {
      Extent extent = ExtentOf(statement);
      std::string_view before = absl::StripTrailingAsciiWhitespace(
          std::string_view(code_).substr(0, extent.start));
      bool starts = !before.empty() && absl::StrContains(";{})", before.back());
      if (!starts || RE2::PartialMatch(statement, *kNoStatement)) continue;
      Add(MistakeKind::kDropped, extent);
    }
  }

  void FindNumbers() {
    static const absl::NoDestructor<RE2> kNumber(
        R"((?:^|[^\w.])(\d+)(?:[^\w.]|$))");
    // `virtual int F() const = 0;`.
    static const absl::NoDestructor<RE2> kPure(
        R"(\)\s*(?:const\s*)?(?:noexcept\s*)?=\s*$)");
    std::string_view rest = code_;
    std::string_view number;
    while (RE2::FindAndConsume(&rest, *kNumber, &number)) {
      Extent extent = ExtentOf(number);
      // The sign behind the number may be the one before the next.
      rest = std::string_view(code_).substr(extent.end);
      if (InConstant(extent.start) ||
          RE2::PartialMatch(std::string_view(code_).substr(0, extent.start),
                            *kPure)) {
        continue;
      }
      Add(MistakeKind::kOneMore, extent);
    }
  }

  // Whether a statement may end before `at`, with the character there.
  bool EndsAStatement(size_t at) const {
    std::string_view behind = std::string_view(code_).substr(at);
    return code_[at - 1] == ';' ||
           (code_[at - 1] == '}' &&
            !absl::StripLeadingAsciiWhitespace(behind).starts_with(','));
  }

  // Whether the brace at `brace` is that of a value.
  bool StartsAValue(size_t brace) const {
    std::string_view before = absl::StripTrailingAsciiWhitespace(
        std::string_view(code_).substr(0, brace));
    // No brace is the first thing in a file.
    return absl::StrContains(
        "(,={", before.substr(std::max(before.size(), size_t{1}) - 1));
  }

  // Where the statement begins that `offset` is in. The braces of a value, as a
  // row of a table, do not end one.
  size_t StartOfStatement(size_t offset) const {
    std::string_view code = code_;
    int depth = 0;
    for (size_t at = offset; at > 0; --at) {
      char sign = code[at - 1];
      if (depth == 0 && EndsAStatement(at)) return at;
      if (sign == ')' || sign == '}') ++depth;
      if (sign != '(' && sign != '{') continue;
      if (depth > 0) {
        --depth;
        continue;
      }
      if (sign == '{' && !StartsAValue(at - 1)) return at;
    }
    return 0;
  }

  // Whether what is there has to be known to the compiler: the line says so,
  // or the statement.
  bool InConstant(size_t offset) const {
    static const absl::NoDestructor<RE2> kConstant(
        R"((?m)\bconstexpr\b|^\s*#|\btemplate\b|\bcase\b|std::array)"
        R"(|\bstatic_assert\b|\bextern\b)");
    std::string_view before = std::string_view(code_).substr(0, offset);
    size_t line = before.rfind('\n') + 1;
    size_t statement = StartOfStatement(offset);
    size_t end = std::min(code_.find('\n', offset), code_.size());
    size_t start = std::min(line, statement);
    return RE2::PartialMatch(std::string_view(code_).substr(start, end - start),
                             *kConstant);
  }

  void FindLiterals() {
    // Strings beside each other are one. A raw string ends at the first bracket
    // with a name and a quote behind it if it has a name, and without if not.
    static const absl::NoDestructor<RE2> kLiteral(
        R"re(((?:\s*(?:R"\((?s:.*?)\)"|R"\w+\((?s:.*?)\)\w+")re"
        R"re(|"(?:[^"\\\n]|\\.)*"))+)|('(?:[^'\\\n]|\\.)+'))re");
    std::string_view rest = literals_;
    std::string_view strings;
    std::string_view character;
    while (RE2::FindAndConsume(&rest, *kLiteral, &strings, &character)) {
      bool is_string = !strings.empty();
      std::string_view literal =
          absl::StripAsciiWhitespace(is_string ? strings : character);
      auto start = static_cast<size_t>(literal.data() - literals_.data());
      if (literal == "\"\"" || InConstant(start)) continue;
      Add(is_string ? MistakeKind::kEmpty : MistakeKind::kOther,
          {.start = start, .end = start + literal.size()});
      // Not where a comment ends a line of it, as the switch repeats it on one
      // line.
      if (is_string && text_.substr(start, literal.size()) == literal) {
        FindAlternatives(literal, start);
      }
    }
  }

  // Each `|a` and `a|` of a literal that is a regular expression.
  void FindAlternatives(std::string_view literal, size_t start) {
    static const absl::NoDestructor<RE2> kAlternative(
        R"re(((?:^"|\((?:\?:)?|\|)(?:[^\\()|"]|\\.)+\||\|(?:[^\\()|"]|\\.)+))re");
    static const absl::NoDestructor<RE2> kOpens(R"re("|\((?:\?:)?)re");
    std::string_view rest = literal;
    std::string_view found;
    while (RE2::FindAndConsume(&rest, *kAlternative, &found)) {
      auto at = static_cast<size_t>(found.data() - literal.data());
      // The sign behind the alternative may be the one before the next.
      if (found.ends_with('|')) {
        rest = literal.substr(at + found.size() - 1);
        if (found.starts_with('|')) found.remove_suffix(1);
      }
      std::string_view gone = found;
      RE2::Consume(&gone, *kOpens);
      auto gone_at = static_cast<size_t>(gone.data() - literal.data());
      Add(MistakeKind::kFewer, {.start = start, .end = start + literal.size()});
      found_.back().gone_start = start + gone_at;
      found_.back().gone_end = start + gone_at + gone.size();
    }
  }

  // Each of the macros that `|` joins, where nothing beside them binds more
  // closely than `|`.
  void FindFlags() {
    static const absl::NoDestructor<RE2> kFlags(
        R"((?:[(,|]|[^=!<>]=|\breturn\b)\s*)"
        R"(([A-Z][A-Z0-9_]+(?:\s*\|\s*[A-Z][A-Z0-9_]+)+))"
        R"(\s*(?:[),;}?:]|\|\|))");
    static const absl::NoDestructor<RE2> kFlag(R"((\w+)\s*(?:\|\s*)?)");
    std::string_view rest = code_;
    std::string_view flags;
    while (RE2::FindAndConsume(&rest, *kFlags, &flags)) {
      Extent extent = ExtentOf(flags);
      // The sign behind them may be the one before the next.
      rest = std::string_view(code_).substr(extent.end);
      // Not where a comment ends a line of it, as the switch repeats it on one
      // line.
      if (InConstant(extent.start) ||
          text_.substr(extent.start, flags.size()) != flags) {
        continue;
      }
      std::string_view last = flags;
      std::string_view flag;
      for (std::string_view left = flags; RE2::Consume(&left, *kFlag, &flag);
           last = flag) {
        Add(MistakeKind::kNoFlag, extent);
        // With the sign behind it, or before the last one.
        found_.back().gone_start =
            left.empty() ? ExtentOf(last).end : ExtentOf(flag).start;
        found_.back().gone_end =
            left.empty() ? extent.end : ExtentOf(left).start;
      }
    }
  }

  std::string_view text_;
  // The file with its comments and its literals blank.
  std::string code_;
  // The file with its comments blank.
  std::string literals_;
  std::vector<SwitchedMistake> found_;
};

// The `}` of the block that begins at `open` of `code`, if one does and it has
// statements of its own.
std::optional<size_t> BodyEnd(std::string_view code, size_t open) {
  if (code[open] != '{') return std::nullopt;
  std::optional<size_t> close = dcfs::ClosingOffset(code, open, '{', '}');
  if (!close.has_value() ||
      !absl::StrContains(code.substr(open, *close - open), ';')) {
    return std::nullopt;
  }
  return close;
}

// Whether the expression that has the block that ends at `close` goes on.
bool GoesOnAfter(std::string_view code, size_t close) {
  size_t next = code.find_first_not_of(" \t\n", close + 1);
  return next != std::string_view::npos &&
         absl::StrContains("),;.]}?:", code[next]);
}

// What a program with a mistake may use. The limit of its memory does not count
// what the kernel holds for it, such as the answers of an io_uring that a loop
// asks for, 1 GB in a second. The kernel does not say whose that is. So after
// each second that the program works, which few unit tests do for one, it ends
// if all that the kernel holds has grown by too much since its start. That is
// by a timer, as a program that it starts would keep a soft limit of a second
// and not what handles the signal. No event says that the kernel holds more.
constexpr std::string_view kMostSeconds = "kSecondsPlanted_ = 0;";
constexpr std::string_view kMostKernel = "kKernelPlanted_ = 0;";
constexpr std::string_view kWork = "rlimit work = {};";
// The include guard's word keeps the function one in a program's file that
// includes a header with switches too. The number is from the environment that
// the kernel gave the process, or that of the process that started it, and so
// on, as a test may start a program with other variables. What starts the guest
// of a test, whose target is among PLANTED_GUESTS, has no mistake. A machine of
// BuildBuddy takes a crash, or too much work or memory, for a failure of its
// own, so a mistake that leads to one ends the program as a failed test does.
constexpr std::string_view kSwitch =
    R"code(#pragma clang diagnostic ignored "-Weverything"
#ifndef PLANTED_MISTAKE_
#define PLANTED_MISTAKE_
#ifdef BEDROCK_BITCODE
extern "C" __attribute__((weak, noinline)) int PlantedInProof_(int number) {
  return number == 1234567890;
}
inline bool IsPlanted_(int number) { return PlantedInProof_(number) != 0; }
#else
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#include <fstream>
#include <iterator>
#include <new>
#include <string>
inline std::string PlantedText_(int pid, const char *name) {
  std::ifstream file("/proc/" + std::to_string(pid) + name);
  return {std::istreambuf_iterator<char>(file), {}};
}
inline std::string PlantedVariable_(const std::string &all, const char *name) {
  std::string start = std::string(1, 0) + name + '=';
  size_t at = all.find(start);
  return at == std::string::npos ? "" : all.c_str() + at + start.size();
}
// 0 for no limits. A run without a mistake has the limits of the others, so its
// number is one that no mistake has.
inline int ReadPlanted_() {
  for (int pid = getpid(); pid > 0;) {
    std::string all = '\0' + PlantedText_(pid, "/environ");
    std::string number = PlantedVariable_(all, "TEST_RUN_NUMBER");
    if (!number.empty()) {
      std::string host = ',' + PlantedVariable_(all, "TEST_TARGET") + ',';
      bool has_guest =
          PlantedVariable_(all, "PLANTED_GUESTS").find(host) != std::string::npos;
      if (has_guest) return 0;
      // The mistakes of the runs, if not each has its own number.
      std::string numbers = PlantedVariable_(all, "PLANTED_NUMBERS");
      int run = atoi(number.c_str());
      if (numbers.empty()) return run;
      size_t at = 0;
      for (; run > 0 && at != std::string::npos; --run) {
        at = numbers.find(',', at);
        if (at != std::string::npos) ++at;
      }
      int listed = at == std::string::npos ? 0 : atoi(numbers.c_str() + at);
      return listed == 0 ? -1 : listed;
    }
    std::string stat = PlantedText_(pid, "/stat");
    size_t name_end = stat.rfind(')');
    if (name_end == std::string::npos) return 0;
    pid = atoi(stat.c_str() + name_end + 4);
  }
  return 0;
}
constexpr int kSecondsPlanted_ = 0;
constexpr long kKernelPlanted_ = 0;
inline long KernelPlanted_() {
  char text[4096] = {};
  int file = open("/proc/meminfo", O_RDONLY | O_CLOEXEC);
  if (read(file, text, sizeof(text) - 1) < 0) return 0;
  close(file);
  const char *line = strstr(text, "SUnreclaim:");
  return line == nullptr ? 0 : atol(line + 11);
}
inline long at_start_planted_ = 0;
inline rlimit data_before_planted_ = {};
inline void WorkedPlanted_(int) {
  int error = errno;
  timespec worked = {};
  clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &worked);
  if (worked.tv_sec >= kSecondsPlanted_) _exit(1);
  if (KernelPlanted_() - at_start_planted_ > kKernelPlanted_) _exit(1);
  errno = error;
}
inline int StartPlanted_() {
  int planted = ReadPlanted_();
  if (planted == 0) return 0;
  static char stack[65536];
  stack_t other = {};
  other.ss_sp = stack;
  other.ss_size = sizeof(stack);
  sigaltstack(&other, nullptr);
  struct sigaction ends = {};
  ends.sa_handler = [](int) { _exit(1); };
  ends.sa_flags = SA_ONSTACK;
  for (int crash : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGTRAP}) {
    sigaction(crash, &ends, nullptr);
  }
  at_start_planted_ = KernelPlanted_();
  struct sigaction worked = {};
  worked.sa_handler = WorkedPlanted_;
  worked.sa_flags = SA_ONSTACK | SA_RESTART;
  sigaction(SIGXCPU, &worked, nullptr);
  sigevent each_second = {};
  each_second.sigev_notify = SIGEV_SIGNAL;
  each_second.sigev_signo = SIGXCPU;
  timer_t timer = {};
  itimerspec second = {{1, 0}, {1, 0}};
  if (timer_create(CLOCK_PROCESS_CPUTIME_ID, &each_second, &timer) == 0) {
    timer_settime(timer, 0, &second, nullptr);
  }
  std::set_new_handler([] { _exit(1); });
  rlimit work = {};
  setrlimit(RLIMIT_CPU, &work);
  // chosen: 256 MiB on a host, where many programs run at once, as a unit
  // test needs less than a tenth. In a guest, whose kernel's command line
  // names the run, its memory is the bound, as thread stacks count too.
  std::ifstream line("/proc/cmdline");
  std::string words{std::istreambuf_iterator<char>(line), {}};
  if (words.find(" TEST_RUN_NUMBER=") == std::string::npos) {
    getrlimit(RLIMIT_DATA, &data_before_planted_);
    rlimit data = {rlim_t{1} << 28, data_before_planted_.rlim_max};
    setrlimit(RLIMIT_DATA, &data);
    // The programs that it starts get back what they had: they may be large
    // ones of others, such as qemu. One with mistakes limits itself.
    pthread_atfork(nullptr, nullptr,
                   [] { setrlimit(RLIMIT_DATA, &data_before_planted_); });
    // The stack of a thread counts towards it, and with 8 MiB each a test
    // would have some 30 threads and wait for those that it cannot have.
    // chosen: 1 MiB, which leaves room for some 250.
    pthread_attr_t small;
    pthread_attr_init(&small);
    pthread_attr_setstacksize(&small, size_t{1} << 20);
    pthread_setattr_default_np(&small);
    pthread_attr_destroy(&small);
  }
  return planted;
}
inline bool IsPlanted_(int number) {
  static const int planted = StartPlanted_();
  return planted == number;
}
#endif
#endif
#line 1
)code";

// `comparison` with its sign changed for when both sides are equal.
std::string OtherBoundary(std::string_view comparison) {
  std::string left;
  std::string sign;
  std::string equal;
  std::string right;
  RE2::FullMatch(comparison, Comparison(), &left, &sign, &equal, &right);
  std::string other = absl::StrCat(left, sign, equal.empty() ? "=" : "", right);
  // The lines keep their numbers.
  absl::c_replace(other, '\n', ' ');
  return other;
}

// The code of `mistake` without the alternative or the flag that is gone.
std::string OneFewer(std::string_view file, const SwitchedMistake &mistake) {
  std::string fewer = absl::StrCat(
      file.substr(mistake.start, mistake.gone_start - mistake.start),
      file.substr(mistake.gone_end, mistake.end - mistake.gone_end));
  // The lines keep their numbers.
  absl::c_replace(fewer, '\n', ' ');
  return fewer;
}

// The header `loop`, which counts its turns. The body of a `for` is behind the
// condition `on_turn`, such as `++ == 0`.
std::string CountedLoop(int number, std::string_view on, std::string_view loop,
                        std::string_view on_turn) {
  std::string name = absl::StrCat("turn", number, "_");
  if (absl::ConsumePrefix(&loop, "while")) {
    return absl::StrCat("for (int ", name, " = 0; ", loop, " && (!", on, " || ",
                        name, "++ == 0);)");
  }
  loop.remove_prefix(loop.find('(') + 1);
  // The other mistake of the loop has its own number there.
  bool has_turn = absl::ConsumePrefix(&loop, "int turn");
  return absl::StrCat("for (int ", name, " = 0", has_turn ? ", turn" : "; ",
                      loop, " if (!", on, " || ", name, on_turn, ")");
}

// The code of `mistake`, a part of `file`, where `text` has the mistakes inside
// it too.
std::string Switched(std::string_view file, const SwitchedMistake &mistake,
                     std::string_view text) {
  std::string on = absl::StrCat("IsPlanted_(", mistake.number, ")");
  std::string_view original =
      file.substr(mistake.start, mistake.end - mistake.start);
  switch (mistake.kind) {
    case MistakeKind::kNever:
      return absl::StrCat(" (!", on, " && (", text, ")) ");
    case MistakeKind::kAlways:
      return absl::StrCat(" (", on, " || (", text, ")) ");
    case MistakeKind::kNegated:
      return absl::StrCat("(", on, " != static_cast<bool>(", text, "))");
    case MistakeKind::kDropped:
      return absl::StrCat("if (!", on, ") { ", text, " }");
    case MistakeKind::kOneMore:
      return absl::StrCat("(", text, " + (", on, " ? 1 : 0))");
    case MistakeKind::kBoundary:
      return absl::StrCat(" (", on, " ? (", OtherBoundary(original), ") : (",
                          text, ")) ");
    case MistakeKind::kDefault:
      return absl::StrCat("{ if (", on, ") return {}; ", text, " }");
    case MistakeKind::kEmpty:
      return absl::StrCat("(", on, " ? \"\" : ", text, ")");
    case MistakeKind::kOther:
      return absl::StrCat("(", on, " ? '\\1' : ", text, ")");
    case MistakeKind::kFewer:
    case MistakeKind::kNoFlag:
      return absl::StrCat("(", on, " ? ", OneFewer(file, mistake), " : ", text,
                          ")");
    case MistakeKind::kOnce:
      return CountedLoop(mistake.number, on, text, "++ == 0");
    case MistakeKind::kNotFirst:
      return CountedLoop(mistake.number, on, text, "++ != 0");
  }
}

// The bytes from `start` to `end` with `mistakes`, which are sorted so that one
// that holds another comes first. One that only laps over another is left out.
// NOLINTNEXTLINE(misc-no-recursion): as deep as mistakes are in one another.
std::string Rewrite(std::string_view text, Extent extent,
                    std::span<const SwitchedMistake> mistakes) {
  std::string out;
  size_t at = extent.start;
  while (!mistakes.empty()) {
    const SwitchedMistake &outer = mistakes.front();
    auto inside = static_cast<size_t>(
        absl::c_find_if(mistakes,
                        [&](const SwitchedMistake &mistake) {
                          return mistake.start >= outer.end;
                        }) -
        mistakes.begin());
    if (outer.end <= extent.end) {
      absl::StrAppend(
          &out, text.substr(at, outer.start - at),
          Switched(text, outer,
                   Rewrite(text, {.start = outer.start, .end = outer.end},
                           mistakes.subspan(1, inside - 1))));
      at = outer.end;
      mistakes = mistakes.subspan(inside);
    } else {
      mistakes = mistakes.subspan(1);
    }
  }
  absl::StrAppend(&out, text.substr(at, extent.end - at));
  return out;
}

}  // namespace

std::vector<SwitchedMistake> FindMistakes(std::string_view text) {
  return Finder(text).Find();
}

std::string WithSwitches(std::string_view text,
                         std::span<const SwitchedMistake> mistakes,
                         const PlantedLimits &limits) {
  std::vector<SwitchedMistake> sorted(mistakes.begin(), mistakes.end());
  absl::c_stable_sort(
      sorted, [](const SwitchedMistake &a, const SwitchedMistake &b) {
        return std::tuple(a.start, b.end) < std::tuple(b.start, a.end);
      });
  // chosen: a second would do for the signal to end the program.
  constexpr int kMoreSeconds = 5;
  std::string seconds =
      absl::StrCat("kSecondsPlanted_ = ", limits.cpu_seconds, ";");
  std::string kernel =
      absl::StrCat("kKernelPlanted_ = ", limits.kernel_kib, ";");
  std::string work = absl::StrCat("rlimit work = {", limits.cpu_seconds, ", ",
                                  limits.cpu_seconds + kMoreSeconds, "};");
  return absl::StrCat(absl::StrReplaceAll(kSwitch, {{kMostSeconds, seconds},
                                                    {kMostKernel, kernel},
                                                    {kWork, work}}),
                      Rewrite(text, {.start = 0, .end = text.size()}, sorted));
}

std::vector<std::pair<size_t, size_t>> StatementAt(std::string_view text,
                                                   int line) {
  std::string code = dcfs::CodeText(text);
  size_t at = 0;
  for (; line > 1 && at < code.size(); ++at) {
    if (code[at] == '\n') --line;
  }
  at = code.find_first_not_of(" \t\n", at);
  std::vector<std::pair<size_t, size_t>> pieces;
  if (at == std::string::npos) return pieces;
  size_t from = at;
  int depth = 0;
  for (; at < code.size(); ++at) {
    char sign = code[at];
    if (std::optional<size_t> close = BodyEnd(code, at); close.has_value()) {
      pieces.emplace_back(from, at + 1);
      from = at = *close;
      // The body of a function or of an `if` ends what began it.
      if (!GoesOnAfter(code, at)) break;
    } else if (absl::StrContains("([{", sign)) {
      ++depth;
    } else if (absl::StrContains(")]}", sign)) {
      --depth;
    } else if (sign == ';' && depth <= 0) {
      break;
    }
  }
  pieces.emplace_back(from, std::min(at + 1, code.size()));
  return pieces;
}

std::string Describe(std::string_view text, const SwitchedMistake &mistake) {
  std::string code(absl::StripAsciiWhitespace(
      text.substr(mistake.start, mistake.end - mistake.start)));
  absl::RemoveExtraAsciiWhitespace(&code);
  std::string_view what = [&]() -> std::string_view {
    switch (mistake.kind) {
      case MistakeKind::kNever:
        return "is always false";
      case MistakeKind::kAlways:
        return "is always true";
      case MistakeKind::kNegated:
        return "is the opposite";
      case MistakeKind::kDropped:
        return "does not run";
      case MistakeKind::kOneMore:
        return "is one more";
      case MistakeKind::kBoundary:
        return "is another when both are equal";
      case MistakeKind::kDefault:
        return "returns the default of its type";
      case MistakeKind::kEmpty:
        return "is empty";
      case MistakeKind::kOther:
        return "is another character";
      case MistakeKind::kFewer:
        return "has one alternative less";
      case MistakeKind::kNoFlag:
        return "has one flag less";
      case MistakeKind::kOnce:
        return "stops after its first turn";
      case MistakeKind::kNotFirst:
        return "leaves out its first turn";
    }
  }();
  return absl::StrCat("line ", mistake.first_line, ": `", code, "` ", what);
}

}  // namespace bedrock
