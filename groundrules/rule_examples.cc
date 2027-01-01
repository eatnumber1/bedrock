// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/rule_examples.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "groundrules/rule_check.h"
#include "groundrules/rule_language.h"

namespace groundrules {
namespace {

// VERDICT | CLAUSES | RULE.
constexpr size_t kFields = 3;

std::optional<Verdict> VerdictNamed(std::string_view word) {
  if (word == "forbidden") return Verdict::kForbidden;
  if (word == "allowed") return Verdict::kAllowed;
  if (word == "required") return Verdict::kRequired;
  return std::nullopt;
}

// The example that a line which is neither blank nor a comment says.
absl::StatusOr<NamedExample> ParseLine(std::string_view line,
                                       const WordList &words) {
  std::vector<std::string_view> fields = absl::StrSplit(line, '|');
  if (fields.size() != kFields) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "a line is VERDICT | CLAUSES | RULE";
  }
  std::string_view verdict_word = absl::StripAsciiWhitespace(fields[0]);
  std::optional<Verdict> verdict = VerdictNamed(verdict_word);
  if (!verdict.has_value()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "the verdict is not forbidden, allowed or required: "
           << verdict_word;
  }

  std::vector<RuleClause> clauses;
  // Each sentence is read alone, so a sentence with no full stop is refused.
  for (const std::string &sentence :
       SplitSentences(absl::StripAsciiWhitespace(fields[1]))) {
    absl::StatusOr<RuleClause> clause = ParseRuleClause(sentence, words);
    if (!clause.ok()) return clause.status();
    clauses.push_back(*std::move(clause));
  }
  if (clauses.empty()) {
    return bedrock::InvalidArgumentErrorBuilder() << "a line has no clause";
  }
  return NamedExample{
      .line = std::string(line),
      .example = {
          .verdict = *verdict,
          .clauses = std::move(clauses),
          .rule = std::string(absl::StripAsciiWhitespace(fields[2])),
      }};
}

}  // namespace

absl::StatusOr<std::vector<NamedExample>> ParseExamples(std::string_view text,
                                                        const WordList &words) {
  std::vector<NamedExample> examples;
  int number = 0;
  for (std::string_view raw : absl::StrSplit(text, '\n')) {
    ++number;
    std::string_view line = absl::StripAsciiWhitespace(raw);
    if (line.empty() || absl::StartsWith(line, "#")) continue;
    absl::StatusOr<NamedExample> example = ParseLine(line, words);
    if (!example.ok()) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "line " << number << ": "
             << example.status().ToString(
                    absl::StatusToStringMode::kWithNoExtraData);
    }
    examples.push_back(*std::move(example));
  }
  if (examples.empty()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "no example: the file has no line that is not blank or a comment";
  }
  return examples;
}

}  // namespace groundrules
