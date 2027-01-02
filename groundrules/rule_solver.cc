// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/rule_solver.h"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"

namespace groundrules {
namespace {

constexpr std::string_view kLetters =
    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
constexpr std::string_view kLettersDigitsAndUnderscore =
    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";

// Whether `name` is a letter, then letters, digits and `_`.
bool IsName(std::string_view name) {
  return !name.empty() && absl::StrContains(kLetters, name[0]) &&
         name.find_first_not_of(kLettersDigitsAndUnderscore) ==
             std::string_view::npos;
}

// Uses `name`, which is refused if it is no name or if it was used before.
absl::Status Use(std::string_view name,
                 absl::btree_set<std::string_view> &used) {
  if (!IsName(name)) {
    return bedrock::InvalidArgumentErrorBuilder() << "not a name: " << name;
  }
  if (!used.insert(name).second) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "name used twice: " << name;
  }
  return absl::OkStatus();
}

// The atoms, the times and the named assertions share one set of names. An
// unnamed assertion has no name to check.
absl::Status CheckNames(const Question &question) {
  absl::btree_set<std::string_view> used;
  for (const std::string &atom : question.atoms) {
    RETURN_IF_ERROR(Use(atom, used));
  }
  for (const std::string &time : question.times) {
    RETURN_IF_ERROR(Use(time, used));
  }
  for (const Assertion &assertion : question.assertions) {
    if (!assertion.name.empty()) {
      RETURN_IF_ERROR(Use(assertion.name, used));
    }
  }
  return absl::OkStatus();
}

// The input of Z3 for `question`. The core is asked for whatever the answer,
// since the answer is not known when the input is written: after sat or unknown
// Z3 prints an error line for the core, which AnswerOf accepts. chosen: the
// rlimit counts steps, not time, so a question that Z3 cannot end is unknown,
// not a hang.
std::string InputOf(const Question &question) {
  // chosen: more than the words around an atom or a formula below take.
  constexpr size_t kAround = 32;
  size_t size = 0;
  for (const std::string &atom : question.atoms) size += atom.size() + kAround;
  for (const std::string &time : question.times) size += time.size() + kAround;
  for (const Assertion &assertion : question.assertions) {
    size += assertion.name.size() + assertion.formula.size() + kAround;
  }
  std::string input;
  // It may be megabytes, and many threads each have one.
  input.reserve(size);
  input =
      "(set-option :produce-unsat-cores true)\n"
      "(set-option :smt.core.minimize true)\n"
      "(set-option :rlimit 50000000)\n";
  for (const std::string &atom : question.atoms) {
    absl::StrAppend(&input, "(declare-const ", atom, " Bool)\n");
  }
  for (const std::string &time : question.times) {
    absl::StrAppend(&input, "(declare-const ", time, " Int)\n");
  }
  for (const Assertion &assertion : question.assertions) {
    if (assertion.name.empty()) {
      absl::StrAppend(&input, "(assert ", assertion.formula, ")\n");
    } else {
      absl::StrAppend(&input, "(assert (! ", assertion.formula, " :named ",
                      assertion.name, "))\n");
    }
  }
  absl::StrAppend(&input, "(check-sat)\n(get-unsat-core)\n");
  return input;
}

// What Z3 prints for the core after sat or unknown: an error, since there is
// no core then. That line is expected, and is the only line after such an
// answer. Its line and column depend on the input, so only its text is checked.
constexpr std::string_view kNoCoreStart = "(error \"line ";
constexpr std::string_view kNoCoreEnd = "unsat core is not available\")";

absl::StatusBuilder Refused(std::string_view output) {
  // chosen: the first of the output, which is what says what went wrong.
  constexpr size_t kMostShown = 500;
  return bedrock::InternalErrorBuilder()
         << "Z3 says: " << output.substr(0, kMostShown);
}

// The answer of Z3 to a question of `question`: its answer line, then the core
// of an unsat answer or the line of no core. Anything else is refused.
absl::StatusOr<SolverAnswer> AnswerOf(std::string_view output,
                                      const Question &question) {
  std::vector<std::string_view> lines =
      absl::StrSplit(output, '\n', absl::SkipEmpty());
  if (lines.size() != 2) return Refused(output);
  SolverAnswer answer;
  if (lines[0] == "sat" || lines[0] == "unknown") {
    answer.possible = lines[0] == "sat" ? Possible::kYes : Possible::kUnknown;
    if (!absl::StartsWith(lines[1], kNoCoreStart) ||
        !absl::EndsWith(lines[1], kNoCoreEnd)) {
      return Refused(output);
    }
    return answer;
  }
  if (lines[0] != "unsat") return Refused(output);
  std::string_view core = lines[1];
  if (!absl::StartsWith(core, "(") || !absl::EndsWith(core, ")")) {
    return Refused(output);
  }
  core = core.substr(1, core.size() - 2);
  absl::btree_set<std::string_view> named;
  for (const Assertion &assertion : question.assertions) {
    named.insert(assertion.name);
  }
  answer.possible = Possible::kNo;
  for (std::string_view name : absl::StrSplit(core, ' ', absl::SkipEmpty())) {
    if (!named.contains(name)) return Refused(output);
    answer.clash.emplace_back(name);
  }
  absl::c_sort(answer.clash);
  return answer;
}

}  // namespace

absl::StatusOr<SolverAnswer> RuleSolver::Ask(const Question &question) {
  RETURN_IF_ERROR(CheckNames(question));
  std::string input = InputOf(question);
  std::array<std::string, 2> argv = {z3_path_, "-in"};
  ASSIGN_OR_RETURN(
      bedrock::ProgramRun run,
      bedrock::RunProgram(z3_path_, argv, bedrock::Capture::kOutput,
                          {.input = input}));
  return AnswerOf(run.output, question);
}

}  // namespace groundrules
