// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/shared_state/unguarded_list.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_set.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "tools/shared_state/judge.h"

namespace bedrock {
namespace {

// The kinds that are no mistake. Any other is one, also one that is not known.
constexpr std::string_view kSafe[] = {"guarded", "atomic"};

// The kinds that the list may have.
constexpr std::string_view kUnsafe[] = {
    "written", "thread_local", "pointer", "callable", "void",
    "opaque",  "union",        "cast",    "guard",    "unchecked"};

// The kinds of the rows that say how a value may pass.
constexpr std::string_view kOfPassing[] = {"passes", "owed"};

constexpr std::string_view kShrinks = "# shrink-only: bars:2";

// Adds the row that `line` is to `rows`. What is wrong with it, or nothing.
std::string AddRow(std::string_view line, absl::btree_set<std::string> &rows) {
  // The name, the kind and the reason.
  constexpr int kFields = 3;
  std::vector<std::string_view> fields =
      absl::StrSplit(line, absl::MaxSplits('|', kFields - 1));
  if (fields.size() != kFields || fields[2].empty()) {
    return absl::StrCat(line, " is no NAME|KIND|REASON");
  }
  if (absl::c_linear_search(kUnsafe, fields[1])) {
    rows.insert(absl::StrCat(fields[0], "|", fields[1]));
  } else if (!absl::c_linear_search(kOfPassing, fields[1])) {
    return absl::StrCat(line, " has no kind that is known");
  }
  return "";
}

}  // namespace

std::vector<std::string> CompareWithList(
    const std::vector<SharedFinding> &findings, std::string_view list) {
  std::vector<std::string> wrong;
  absl::btree_set<std::string> rows;
  std::vector<std::string_view> lines = absl::StrSplit(list, '\n');
  if (!absl::c_linear_search(lines, kShrinks)) {
    wrong.push_back(absl::StrCat("the list has no line `", kShrinks,
                                 "`, so it could grow"));
  }
  for (std::string_view line : lines) {
    if (line.empty() || absl::StartsWith(line, "#")) continue;
    std::string bad = AddRow(line, rows);
    if (!bad.empty()) wrong.push_back(bad);
  }
  for (const SharedFinding &finding : findings) {
    if (absl::c_linear_search(kSafe, finding.kind)) continue;
    std::string row = absl::StrCat(finding.name, "|", finding.kind);
    if (rows.erase(row) > 0) continue;
    wrong.push_back(
        absl::StrCat(row, " is shared and unguarded: ", finding.why));
  }
  for (const std::string &row : rows) {
    wrong.push_back(absl::StrCat("the list has ", row,
                                 ", which is no finding: take it out"));
  }
  return wrong;
}

}  // namespace bedrock
