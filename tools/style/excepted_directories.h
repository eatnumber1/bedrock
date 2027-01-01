// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The directories that one check leaves out, for the reason above each.
#ifndef BEDROCK_TOOLS_STYLE_EXCEPTED_DIRECTORIES_H_
#define BEDROCK_TOOLS_STYLE_EXCEPTED_DIRECTORIES_H_

#include <string>
#include <string_view>
#include <vector>

#include "tools/style/allowlist.h"

namespace dcfs {

// The check that asks what another request may do meanwhile
// (tools/tidy_plugin/README.md). No other can be told to leave code out.
inline constexpr std::string_view kUnstableElementRule =
    "bedrock-unstable-element";

// A line of a list that is no comment.
struct ExplainedLine {
  int number;
  std::string text;
  // Whether the comment directly above says why: never the list's header, and
  // never another line's.
  bool has_reason;
};

std::vector<ExplainedLine> ExplainedLines(std::string_view list);

struct Judged {
  Allowlist found;
  std::vector<std::string> problems;
};

// `found` without the findings of kUnstableElementRule below the directories
// of `list`, a line `path/` for each. A line with no reason is a problem, and
// with StaleLines::kAll one that leaves nothing out.
Judged WithoutExcepted(const Allowlist &found, std::string_view list,
                       StaleLines stale);

}  // namespace dcfs

#endif  // BEDROCK_TOOLS_STYLE_EXCEPTED_DIRECTORIES_H_
