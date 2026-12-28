// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/blocking/report.h"

#include <string>
#include <string_view>

#include "absl/container/btree_set.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"

namespace dcfs {

std::string ReportProblems(std::string_view report,
                           const absl::btree_set<std::string> &expected) {
  if (!absl::StartsWith(report, "coroutines: ") ||
      absl::StartsWith(report, "coroutines: 0\n")) {
    return "no coroutine in it, so this test says nothing; fix: name a "
           "library that has one, or delete the test\n";
  }
  absl::btree_set<std::string> found;
  std::string problems;
  std::string_view advice;
  bool unexpected = false;
  for (std::string_view line : absl::StrSplit(report, '\n')) {
    if (absl::StartsWith(line, "fix: ")) {
      advice = line;
    } else if (absl::StrContains(line, " -> ")) {
      found.emplace(line);
      unexpected = !expected.contains(line);
    } else if (!absl::StartsWith(line, " ")) {
      unexpected = false;
    }
    if (unexpected) {
      absl::StrAppend(&problems, line, "\n");
    }
  }
  if (!problems.empty()) {
    absl::StrAppend(&problems, "\n", advice, "\n");
  }
  for (std::string_view call : expected) {
    if (!found.contains(call)) {
      absl::StrAppend(&problems, "not found: ", call, "\n");
    }
  }
  return problems;
}

}  // namespace dcfs
