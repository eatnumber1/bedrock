// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/style/excepted_directories.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "tools/style/allowlist.h"
#include "tools/style/suppressions.h"

namespace dcfs {

std::vector<ExplainedLine> ExplainedLines(std::string_view list) {
  std::vector<ExplainedLine> lines;
  std::string reason;
  int number = 0;
  for (std::string_view line : absl::StrSplit(list, '\n')) {
    ++number;
    line = absl::StripAsciiWhitespace(line);
    if (line.starts_with('#') && !line.starts_with("# shrink-only:")) {
      absl::StrAppend(&reason, line, " ");
      continue;
    }
    if (!line.empty() && !line.starts_with('#')) {
      lines.push_back({.number = number,
                       .text = std::string(line),
                       .has_reason = HasReason(reason)});
    }
    reason.clear();
  }
  return lines;
}

Judged WithoutExcepted(const Allowlist &found, std::string_view list,
                       StaleLines stale) {
  Judged judged;
  std::vector<ExplainedLine> lines = ExplainedLines(list);
  auto has = [](const ExplainedLine &line, const FindingKey &key) {
    return key.rule == kUnstableElementRule && line.text.ends_with('/') &&
           key.file.starts_with(line.text);
  };
  for (const ExplainedLine &line : lines) {
    std::string start =
        absl::StrCat("tools/unstable_element_directories.txt:", line.number,
                     ": ", line.text);
    if (!line.has_reason) {
      judged.problems.push_back(absl::StrCat(
          start,
          " has no reason above it; fix: write a comment line directly above "
          "that says why nothing there runs while another has a reference, or "
          "delete the line"));
    }
    if (!line.text.ends_with('/')) {
      judged.problems.push_back(
          absl::StrCat(start, " is no directory: it ends in no `/`"));
    } else if (stale == StaleLines::kAll &&
               absl::c_none_of(found.counts, [&](const auto &of_key) {
                 return has(line, of_key.first);
               })) {
      judged.problems.push_back(
          absl::StrCat(start, " leaves out no finding of ",
                       kUnstableElementRule, ": delete the line"));
    }
  }
  judged.found = Filtered(found, [&](const FindingKey &key) {
    return absl::c_none_of(
        lines, [&](const ExplainedLine &line) { return has(line, key); });
  });
  return judged;
}

}  // namespace dcfs
