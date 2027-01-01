// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The plain-text report of rule_logic_report (rule_logic_main.cc): what the
// questions found, and what the rules say of each example. What
// fails for a finding is //groundrules:rule_logic_rules_test.
#ifndef GROUNDRULES_RULE_REPORT_H_
#define GROUNDRULES_RULE_REPORT_H_

#include <string>
#include <vector>

#include "groundrules/rule_logic.h"

namespace groundrules {

// An example of the examples file and what the rules say of it.
struct JudgedExample {
  std::string line;  // as written in the file
  ExampleResult result;
};

// What was read and found.
struct RuleReport {
  int sentences_read = 0;
  // Each sentence that was not read, with its rule and the reason; then what
  // RuleLogic::NotRead gives.
  std::vector<std::string> not_read;
  std::vector<Finding> findings;  // of every kind
  std::vector<JudgedExample> examples;
};

// `report` as text: a first line with the counts, then a section for
// the examples that are not as expected, then one for each kind of finding,
// then the sentences that were not read. Each section that has no line says
// `none`.
std::string FormatReport(const RuleReport &report);

}  // namespace groundrules

#endif  // GROUNDRULES_RULE_REPORT_H_
