// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the report is a std::string, whose code crux-llvm
// cannot run.
#include "groundrules/rule_report.h"

#include <string>
#include <vector>

#include "groundrules/rule_examples.h"
#include "groundrules/rule_logic.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

constexpr int kSentences = 5;

// Compares the whole text, so that a change of any line shows.
TEST(RuleReportTest, FormatsCountsExamplesFindingsAndNotRead) {
  RuleReport report;
  report.sentences_read = kSentences;
  report.not_read = {"process/x: An agent sends a tree. (no such word)"};
  report.findings = {
      {.kind = Finding::Kind::kContradiction,
       .scene = "an agent pushes a branch",
       .rules = {"a: first", "b: second"}},
      {.kind = Finding::Kind::kForbiddenCondition,
       .scene = "an agent pushes main",
       .rules = {"f: when", "g: never"}},
      {.kind = Finding::Kind::kUnusable,
       .scene = "an agent pushes a branch",
       .rules = {"c: allow"}},
      {.kind = Finding::Kind::kUndecided,
       .scene = "a scene",
       .rules = {"d: x"}},
      {.kind = Finding::Kind::kFollows,
       .scene = "a scene of two",
       .rules = {"e: y"}},
  };
  report.examples = {
      {.line = "allowed | An agent reads a branch. |",
       .result = {.verdict = Verdict::kAllowed, .as_expected = true}},
      {.line = "forbidden | An agent deletes a branch. | x",
       .result = {.verdict = Verdict::kAllowed,
                  .rules = {"r3: text"},
                  .as_expected = false}},
      {.line = "required | An agent signs a commit. | y",
       .result = {.verdict = Verdict::kAllowed, .as_expected = false}},
      // The words of the other verdicts.
      {.line = "allowed | f |", .result = {.verdict = Verdict::kForbidden}},
      {.line = "allowed | r |", .result = {.verdict = Verdict::kRequired}},
      {.line = "allowed | c |", .result = {.verdict = Verdict::kContradictory}},
  };

  EXPECT_EQ(FormatReport(report),
            "sentences read: 5, not read: 1, contradictions: 1, "
            "conditions that are forbidden: 1, "
            "permissions that cannot be used: 1, undecided: 1, "
            "follow from others: 1, examples as expected: 1 of 6\n"
            "\n"
            "Examples\n"
            "forbidden | An agent deletes a branch. | x\n"
            "  the rules say: allowed\n"
            "  rules:\n"
            "    r3: text\n"
            "required | An agent signs a commit. | y\n"
            "  the rules say: allowed\n"
            "  rules:\n"
            "    none\n"
            "allowed | f |\n"
            "  the rules say: forbidden\n"
            "  rules:\n"
            "    none\n"
            "allowed | r |\n"
            "  the rules say: required\n"
            "  rules:\n"
            "    none\n"
            "allowed | c |\n"
            "  the rules say: nothing, for they contradict each other\n"
            "  rules:\n"
            "    none\n"
            "\n"
            "Contradictions\n"
            "an agent pushes a branch\n"
            "  a: first\n"
            "  b: second\n"
            "\n"
            "Conditions that the other rules forbid\n"
            "an agent pushes main\n"
            "  f: when\n"
            "  g: never\n"
            "\n"
            "Permissions that cannot be used\n"
            "an agent pushes a branch\n"
            "  c: allow\n"
            "\n"
            "Undecided\n"
            "a scene\n"
            "  d: x\n"
            "\n"
            "Follows from others\n"
            "a scene of two\n"
            "  e: y\n"
            "\n"
            "Not read\n"
            "process/x: An agent sends a tree. (no such word)\n");
}

TEST(RuleReportTest, EmptyReportSaysNoneInEachSection) {
  EXPECT_EQ(FormatReport(RuleReport()),
            "sentences read: 0, not read: 0, contradictions: 0, "
            "conditions that are forbidden: 0, "
            "permissions that cannot be used: 0, undecided: 0, "
            "follow from others: 0, examples as expected: 0 of 0\n"
            "\n"
            "Examples\n"
            "none\n"
            "\n"
            "Contradictions\n"
            "none\n"
            "\n"
            "Conditions that the other rules forbid\n"
            "none\n"
            "\n"
            "Permissions that cannot be used\n"
            "none\n"
            "\n"
            "Undecided\n"
            "none\n"
            "\n"
            "Follows from others\n"
            "none\n"
            "\n"
            "Not read\n"
            "none\n");
}

}  // namespace
}  // namespace groundrules
