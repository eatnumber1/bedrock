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
  bool unexpected = false;
  for (std::string_view line : absl::StrSplit(report, '\n')) {
    if (absl::StrContains(line, " -> ")) {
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
    absl::StrAppend(
        &problems,
        "\nEach is a call in a coroutine that may block its thread, and every "
        "coroutine there; fix: await its namesake in co::syscalls, or "
        "co::Blocking(call). If it has to block here, "
        "bedrock::BlockOnPurpose(\"why\", call). If the call is not in a list "
        "of known calls, add it to one (tools/blocking/calls.txt says how)\n");
  }
  for (std::string_view call : expected) {
    if (!found.contains(call)) {
      absl::StrAppend(&problems, "not found: ", call, "\n");
    }
  }
  return problems;
}

}  // namespace dcfs
