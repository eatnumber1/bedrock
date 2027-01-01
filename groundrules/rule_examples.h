// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The examples of what the rules say of some acts (docs/rules/examples.txt).
// A line is `VERDICT | CLAUSES | RULE`: VERDICT is `forbidden`, `allowed` or
// `required`; CLAUSES are one or more sentences of the rule language
// (rule_language.h), each with its full stop; RULE is the id of the rule that
// decides the act, such as `process/worktrees`, or empty. A blank line and a
// line that starts with `#` are not read.
#ifndef GROUNDRULES_RULE_EXAMPLES_H_
#define GROUNDRULES_RULE_EXAMPLES_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "groundrules/rule_language.h"

namespace groundrules {

enum class Verdict {
  kForbidden,
  kAllowed,
  kRequired,
  // The rules contradict each other before the act is judged. No example
  // expects it.
  kContradictory,
};

// What the rules should say of an act: the last of `clauses`, where the others
// hold. The same term in two clauses names one thing.
struct Example {
  Verdict verdict = Verdict::kAllowed;
  std::vector<RuleClause> clauses;
  std::string rule;  // the id of a rule that decides it, or empty
};

// One example, with its line of the file.
struct NamedExample {
  std::string line;  // the line without its line end, as written
  Example example;
};

// The examples of `text`, in order. An error is InvalidArgument and names the
// line that is wrong. A text with no example is an error too: a check that
// reads nothing gives no answer.
absl::StatusOr<std::vector<NamedExample>> ParseExamples(std::string_view text,
                                                        const WordList &words);

}  // namespace groundrules

#endif  // GROUNDRULES_RULE_EXAMPLES_H_
