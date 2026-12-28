// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/time_verdict_checks.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "checks/code_statements.h"
#include "checks/comment_text.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"
#include "tools/style/cxx_text.h"

namespace groundrules {
namespace {

constexpr Rule kLoadAgnosticTests("docs/rules/style/load-agnostic-tests.md");

// What an expression says of the time.
enum class Time {
  kNone,
  kReading,   // what a clock said
  kMeasured,  // how long something took, or a reading moved by some time
};

struct Names {
  // The names that hold a time.
  absl::flat_hash_map<std::string, Time> held;
  // The functions that return a reading.
  absl::flat_hash_set<std::string> clocks;
  // The functions with a sum or a difference in them, which make a time that
  // was measured of the readings that they get.
  absl::flat_hash_set<std::string> sums;
};

// The body of a function, or of a TEST.
struct Body {
  std::string name;
  size_t begin = 0;
  size_t end = 0;
};

bool IsTestMacro(std::string_view name) { return name.starts_with("TEST"); }

// The outermost bodies of `code` that have a name.
std::vector<Body> Bodies(std::string_view code) {
  static const absl::NoDestructor<RE2> kHead(
      R"((\w+)\s*\([^;{}]*\)[\w\s<>:*&,.()\[\]-]*\{)");
  static const absl::NoDestructor<RE2> kKeyword("if|for|while|switch|catch");
  std::vector<Body> bodies;
  std::string_view rest = code;
  std::string name;
  while (RE2::FindAndConsume(&rest, *kHead, &name)) {
    if (RE2::FullMatch(name, *kKeyword)) continue;
    size_t open = code.size() - rest.size() - 1;
    size_t close =
        dcfs::ClosingOffset(code, open, '{', '}').value_or(code.size());
    bodies.push_back({.name = name, .begin = open, .end = close});
    rest = code.substr(close);
  }
  return bodies;
}

bool ReadsAClock(std::string_view expression) {
  static const absl::NoDestructor<RE2> kClock(
      R"(\babsl::Now\(\)|\bGetCurrentTimeNanos\(|\bclock_gettime\(|)"
      R"(\w_clock::now\(|\bgettimeofday\(|\btime\((?:nullptr|NULL|0)\)|)"
      R"(\bCycleClock::Now\()");
  return RE2::PartialMatch(expression, *kClock);
}

bool HasSumOrDifference(std::string_view expression) {
  static const absl::NoDestructor<RE2> kSign(R"([\w)\]]\s+[-+]\s+[\w(*])");
  return RE2::PartialMatch(expression, *kSign);
}

// What `expression` says of the time, by the `names` it uses.
Time TimeOf(std::string_view expression, const Names &names) {
  static const absl::NoDestructor<RE2> kName(R"(\b([A-Za-z_]\w*)\b(\s*\(?))");
  static const absl::NoDestructor<RE2> kSince(R"(\babsl::Since\()");
  if (RE2::PartialMatch(expression, *kSince)) return Time::kMeasured;
  bool reading = ReadsAClock(expression);
  bool sum = HasSumOrDifference(expression);
  std::string_view rest = expression;
  std::string name;
  std::string call;
  while (RE2::FindAndConsume(&rest, *kName, &name, &call)) {
    if (absl::StrContains(call, '(')) {
      reading = reading || names.clocks.contains(name);
      sum = sum || names.sums.contains(name);
      continue;
    }
    auto held = names.held.find(name);
    if (held == names.held.end()) continue;
    if (held->second == Time::kMeasured) return Time::kMeasured;
    reading = reading || held->second == Time::kReading;
  }
  if (!reading) return Time::kNone;
  return sum ? Time::kMeasured : Time::kReading;
}

// The functions of `bodies` that return a reading: those that read a clock, and
// those that call one of them.
absl::flat_hash_set<std::string> ClocksOf(std::string_view code,
                                          const std::vector<Body> &bodies) {
  static const absl::NoDestructor<RE2> kReturn(
      R"(\breturn\s+[^;\s]|\bASSIGN_OR_RETURN\()");
  Names names;
  for (size_t before = names.clocks.size() + 1;
       before != names.clocks.size();) {
    before = names.clocks.size();
    for (const Body &body : bodies) {
      std::string_view inside = code.substr(body.begin, body.end - body.begin);
      if (!IsTestMacro(body.name) && RE2::PartialMatch(inside, *kReturn) &&
          TimeOf(inside, names) != Time::kNone) {
        names.clocks.insert(body.name);
      }
    }
  }
  return names.clocks;
}

// A name that is given a value, at `at`, or a comparison of `sides`.
struct Event {
  size_t at = 0;
  size_t end = 0;
  std::string assigned;  // empty for a comparison
  std::vector<std::string_view> sides;
};

// The end of the expression that begins at `at`: the bracket that closes what
// is around it, or one of `stops` outside every bracket.
size_t ExpressionEnd(std::string_view code, size_t at, const RE2 &stops) {
  int depth = 0;
  for (; at < code.size(); ++at) {
    if (depth == 0 && RE2::PartialMatch(code.substr(at, 2), stops)) return at;
    if (absl::StrContains("({[", code[at])) ++depth;
    if (absl::StrContains(")}]", code[at]) && --depth < 0) return at;
  }
  return at;
}

// Where the expression that ends at `at` begins, as ExpressionEnd.
size_t ExpressionBegin(std::string_view code, size_t at, const RE2 &stops) {
  int depth = 0;
  for (; at > 0; --at) {
    char before = code[at - 1];
    if (depth == 0 && RE2::PartialMatch(code.substr(at - 1, 2), stops)) {
      return at;
    }
    if (absl::StrContains(")}]", before)) ++depth;
    if (absl::StrContains("({[", before) && --depth < 0) return at;
  }
  return at;
}

// `NAME = VALUE;`, and `NAME += VALUE;`, whose value has NAME in it.
void AddAssignments(std::string_view code, const Body &body,
                    std::vector<Event> &events) {
  static const absl::NoDestructor<RE2> kAssign(R"(\b(\w+)\s*([-+]?)=[^=])");
  static const absl::NoDestructor<RE2> kStops("^[;,]");
  std::string_view rest = code.substr(0, body.end);
  rest.remove_prefix(body.begin);
  std::string_view name;
  std::string_view sum;
  while (RE2::FindAndConsume(&rest, *kAssign, &name, &sum)) {
    size_t begin = body.end - rest.size() - 1;
    size_t end = ExpressionEnd(code, begin, *kStops);
    Event event = {.at = end,
                   .end = end,
                   .assigned = std::string(name),
                   .sides = {code.substr(begin, end - begin)}};
    if (!sum.empty()) event.sides.push_back(name);
    events.push_back(event);
  }
}

// `TYPE NAME(VALUE);`, and the same with braces.
void AddDefinitions(std::string_view code, const Body &body,
                    std::vector<Event> &events) {
  static const absl::NoDestructor<RE2> kDefinition(
      R"([;{}]\s*(?:const\s+)?([\w:]+)(?:<[^;(){}]*>)?\s+(\w+)([({]))");
  static const absl::NoDestructor<RE2> kKeyword("(?:co_)?return|else|new");
  std::string_view rest = code.substr(0, body.end);
  rest.remove_prefix(body.begin);
  std::string type;
  std::string name;
  std::string opener;
  while (RE2::FindAndConsume(&rest, *kDefinition, &type, &name, &opener)) {
    if (RE2::FullMatch(type, *kKeyword)) continue;
    size_t begin = body.end - rest.size();
    size_t end = dcfs::ClosingOffset(code, begin - 1, opener[0],
                                     opener == "(" ? ')' : '}')
                     .value_or(body.end);
    events.push_back({.at = end,
                      .end = end,
                      .assigned = name,
                      .sides = {code.substr(begin, end - begin)}});
  }
}

// What a call of `macro` with `arguments` does, or nullopt.
std::optional<Event> EventOf(std::string_view macro,
                             const std::vector<std::string_view> &arguments) {
  static const absl::NoDestructor<RE2> kLastName(R"((\w+)\s*$)");
  static const absl::NoDestructor<RE2> kOrder(
      R"(\b(?:Lt|Le|Gt|Ge|DoubleNear|FloatNear)\s*\()");
  if (arguments.size() < 2) return std::nullopt;
  Event event;
  static const absl::NoDestructor<RE2> kComparison("(?:EXPECT|ASSERT)_[A-Z]+");
  if (RE2::FullMatch(macro, *kComparison)) {
    if (macro.ends_with("THAT") && !RE2::PartialMatch(arguments[1], *kOrder)) {
      return std::nullopt;
    }
    event.sides = arguments;
    return event;
  }
  // clock_gettime gives the reading to its second argument.
  bool clock = macro == "clock_gettime";
  if (!RE2::PartialMatch(arguments[clock ? 1 : 0], *kLastName,
                         &event.assigned)) {
    return std::nullopt;
  }
  bool gives_reading = clock || macro == "gettimeofday";
  event.sides = {gives_reading ? "absl::Now()" : arguments[1]};
  return event;
}

// The macros and the functions that give a name a value, and the macros that
// compare.
void AddMacros(std::string_view code, const Body &body,
               std::vector<Event> &events) {
  static const absl::NoDestructor<RE2> kMacro(
      R"(\b(\w*ASSIGN_OR_RETURN|\w*AND_ASSIGN|clock_gettime|gettimeofday|)"
      R"((?:EXPECT|ASSERT)_(?:LT|LE|GT|GE|NEAR|THAT))\s*\()");
  std::string_view rest = code.substr(0, body.end);
  rest.remove_prefix(body.begin);
  std::string macro;
  while (RE2::FindAndConsume(&rest, *kMacro, &macro)) {
    size_t begin = body.end - rest.size();
    size_t end =
        dcfs::ClosingOffset(code, begin - 1, '(', ')').value_or(body.end);
    std::optional<Event> event =
        EventOf(macro, CodeArguments(code.substr(begin, end - begin)));
    if (!event.has_value()) continue;
    event->at = begin;
    event->end = end;
    events.push_back(*std::move(event));
  }
}

// The comparisons that an operator makes. One with no space on each side is a
// bracket of a template.
void AddOperators(std::string_view code, const Body &body,
                  std::vector<Event> &events) {
  static const absl::NoDestructor<RE2> kOperator(R"(\s([<>]=?)\s)");
  static const absl::NoDestructor<RE2> kStops(R"(^(?:[;,?]|: |&&|\|\||<<))");
  std::string_view rest = code.substr(0, body.end);
  rest.remove_prefix(body.begin);
  std::string_view sign;
  while (RE2::FindAndConsume(&rest, *kOperator, &sign)) {
    size_t after = body.end - rest.size();
    size_t at = after - 1 - sign.size();
    size_t begin = ExpressionBegin(code, at, *kStops);
    size_t end = ExpressionEnd(code, after, *kStops);
    events.push_back({.at = at,
                      .end = end,
                      .sides = {code.substr(begin, at - begin),
                                code.substr(after, end - after)}});
  }
}

// A member of a class, which more than one body may set.
bool IsMember(std::string_view name) { return name.ends_with('_'); }

// The comparisons in `body` of a time that was measured. `names` holds the
// members, and gets those that the body sets.
std::vector<Event> Verdicts(std::string_view code, const Body &body,
                            Names &names) {
  std::vector<Event> events;
  AddAssignments(code, body, events);
  AddDefinitions(code, body, events);
  AddMacros(code, body, events);
  AddOperators(code, body, events);
  absl::c_stable_sort(
      events, [](const Event &a, const Event &b) { return a.at < b.at; });
  absl::erase_if(names.held,
                 [](const auto &held) { return !IsMember(held.first); });
  std::vector<Event> verdicts;
  for (const Event &event : events) {
    Time time = Time::kNone;
    for (std::string_view side : event.sides) {
      time = std::max(time, TimeOf(side, names));
    }
    if (event.assigned.empty()) {
      if (time == Time::kMeasured) verdicts.push_back(event);
    } else if (time != Time::kNone || !IsMember(event.assigned)) {
      names.held[event.assigned] = time;
    }
  }
  return verdicts;
}

bool SaysWhy(std::string_view comment) {
  static const absl::NoDestructor<RE2> kWhy(R"(\blower bound:\s*\S)");
  return RE2::PartialMatch(comment, *kWhy);
}

}  // namespace

std::vector<Refusal> TimeVerdictsExplained(std::string_view path,
                                           std::string_view text) {
  std::string blanked = dcfs::CodeText(text);
  std::string_view code = blanked;
  CommentLines comments = ReadComments(path, text);
  std::vector<Body> bodies = Bodies(code);
  Names names;
  names.clocks = ClocksOf(code, bodies);
  for (const Body &body : bodies) {
    if (HasSumOrDifference(code.substr(body.begin, body.end - body.begin))) {
      names.sums.insert(body.name);
    }
  }
  // A test may come before the function that sets the member that it compares.
  for (const Body &body : bodies) Verdicts(code, body, names);
  std::vector<Refusal> refusals;
  absl::flat_hash_set<int> lines;
  for (const Body &body : bodies) {
    for (const Event &verdict : Verdicts(code, body, names)) {
      int line = LineOfOffset(code, verdict.at);
      if (StatementHasComment(comments, code, verdict.at, verdict.end,
                              SaysWhy) ||
          !lines.insert(line).second) {
        continue;
      }
      refusals.emplace_back(
          Phrase::About(absl::StrCat(path, ":", line),
                        "a test compares how long something took"),
          Phrase("wait for the event, or count what happened; if time is the "
                 "subject of the test, and load can only make it longer, say "
                 "so in a comment on it: `lower bound: REASON`"),
          kLoadAgnosticTests);
    }
  }
  return refusals;
}

}  // namespace groundrules
