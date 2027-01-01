// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/rule_report.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "groundrules/rule_examples.h"
#include "groundrules/rule_logic.h"

namespace groundrules {
namespace {

std::string_view VerdictWord(Verdict verdict) {
  switch (verdict) {
    case Verdict::kForbidden:
      return "forbidden";
    case Verdict::kAllowed:
      return "allowed";
    case Verdict::kRequired:
      return "required";
    case Verdict::kContradictory:
      break;
  }
  return "nothing, for they contradict each other";
}

int CountKind(const std::vector<Finding> &findings, Finding::Kind kind) {
  int count = 0;
  for (const Finding &finding : findings) {
    if (finding.kind == kind) ++count;
  }
  return count;
}

// A heading, then the scene of each finding of `kind` with its rules, one
// per line.
void AppendFindings(std::string_view heading, Finding::Kind kind,
                    const std::vector<Finding> &findings, std::string &out) {
  absl::StrAppend(&out, heading, "\n");
  if (CountKind(findings, kind) == 0) absl::StrAppend(&out, "none\n");
  for (const Finding &finding : findings) {
    if (finding.kind != kind) continue;
    absl::StrAppend(&out, finding.scene, "\n");
    for (const std::string &rule : finding.rules) {
      absl::StrAppend(&out, "  ", rule, "\n");
    }
  }
  absl::StrAppend(&out, "\n");
}

}  // namespace

std::string FormatReport(const RuleReport &report) {
  int as_expected = 0;
  for (const JudgedExample &example : report.examples) {
    if (example.result.as_expected) ++as_expected;
  }

  // The counts say what the report is about, so that a reader need not count.
  const std::vector<Finding> &findings = report.findings;
  int contradictions = CountKind(findings, Finding::Kind::kContradiction);
  int unusable = CountKind(findings, Finding::Kind::kUnusable);
  int forbidden = CountKind(findings, Finding::Kind::kForbiddenCondition);
  int undecided = CountKind(findings, Finding::Kind::kUndecided);
  int follows = CountKind(findings, Finding::Kind::kFollows);
  std::string out;
  absl::StrAppend(&out, "sentences read: ", report.sentences_read,
                  ", not read: ", report.not_read.size(),
                  ", contradictions: ", contradictions,
                  ", conditions that are forbidden: ", forbidden,
                  ", permissions that cannot be used: ", unusable,
                  ", undecided: ", undecided, ", follow from others: ", follows,
                  ", examples as expected: ", as_expected, " of ",
                  report.examples.size(), "\n\n");

  // An example that the rules do not say as it is written. What the rules say
  // is a result for a reader to judge, and which rules say so is the reason.
  absl::StrAppend(&out, "Examples\n");
  bool any = false;
  for (const JudgedExample &example : report.examples) {
    if (example.result.as_expected) continue;
    any = true;
    absl::StrAppend(&out, example.line,
                    "\n  the rules say: ", VerdictWord(example.result.verdict),
                    "\n  rules:\n");
    if (example.result.rules.empty()) absl::StrAppend(&out, "    none\n");
    for (const std::string &rule : example.result.rules) {
      absl::StrAppend(&out, "    ", rule, "\n");
    }
  }
  if (!any) absl::StrAppend(&out, "none\n");
  absl::StrAppend(&out, "\n");

  AppendFindings("Contradictions", Finding::Kind::kContradiction,
                 report.findings, out);
  // The condition of the first rule of each holds only where the others are
  // broken.
  AppendFindings("Conditions that the other rules forbid",
                 Finding::Kind::kForbiddenCondition, report.findings, out);
  AppendFindings("Permissions that cannot be used", Finding::Kind::kUnusable,
                 report.findings, out);
  AppendFindings("Undecided", Finding::Kind::kUndecided, report.findings, out);
  AppendFindings("Follows from others", Finding::Kind::kFollows, report.findings,
                 out);

  absl::StrAppend(&out, "Not read\n");
  if (report.not_read.empty()) absl::StrAppend(&out, "none\n");
  for (const std::string &entry : report.not_read) {
    absl::StrAppend(&out, entry, "\n");
  }
  return out;
}

}  // namespace groundrules
