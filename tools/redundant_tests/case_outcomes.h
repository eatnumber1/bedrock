// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which mistakes the cases of googletest programs catch, and which cases that
// shows not to be redundant beside another
// (docs/rules/style/test-each-behaviour-one-way.md).
#ifndef BEDROCK_TOOLS_REDUNDANT_TESTS_CASE_OUTCOMES_H_
#define BEDROCK_TOOLS_REDUNDANT_TESTS_CASE_OUTCOMES_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"

namespace bedrock {

// SUITE.CASE, by which the instances of a parameterized case are one.
struct CaseResult {
  bool failed = false;
};
using CaseResults = absl::btree_map<std::string, CaseResult>;

// Adds how each case ended, by the output of a googletest program, to
// `results`. A case has failed if one of its instances did, and also if the
// program ended in it: that case is returned, or "". Not a case that the
// program did not come to.
std::string AddCaseResults(std::string_view log, CaseResults &results);

// What one case did with each mistake.
struct CaseRecord {
  // The numbers of the mistakes that it failed on, and that it passed.
  absl::btree_set<int> caught = {};
  absl::btree_set<int> missed = {};
};
// By the case.
using CaseRecords = absl::btree_map<std::string, CaseRecord>;

void AddResults(int mistake, const CaseResults &results, CaseRecords &records);

// The cases of `records` that miss nothing which `name` catches: it may be
// redundant beside each of them. All others, if it catches nothing.
std::vector<std::string> MayRepeat(const CaseRecords &records,
                                   std::string_view name);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_REDUNDANT_TESTS_CASE_OUTCOMES_H_
