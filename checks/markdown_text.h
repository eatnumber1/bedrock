// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the checks read in the text of a Markdown file.
#ifndef GROUNDRULES_CHECKS_MARKDOWN_TEXT_H_
#define GROUNDRULES_CHECKS_MARKDOWN_TEXT_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_set.h"

namespace groundrules {

struct MarkdownLine {
  std::string_view text;
  bool fenced = false;  // in a code fence, or the line that opens or closes one
};

std::vector<MarkdownLine> MarkdownLines(std::string_view text);

// A code span with its backticks, as offsets into the text it was found in.
struct CodeSpan {
  size_t begin = 0;
  size_t end = 0;
};

// The spans that a run of backticks opens and an equal run closes.
std::vector<CodeSpan> CodeSpans(std::string_view text);

// The line that begins each code span that a line break within a paragraph
// splits: it shows as a space.
std::vector<int> SplitCodeSpanLines(std::string_view text);

// The lines with a bullet whose marker is not `-`, and those that open a code
// fence and name no language. A fence in a block quote is not seen.
std::vector<int> MarkdownFormProblemLines(std::string_view text);

// The lines that say I, we, our or us outside code and double quotes.
std::vector<int> FirstPersonLines(std::string_view text);

// Whether `text` says that a program made it.
bool IsGeneratedPage(std::string_view text);

// The headings outside code fences, without their `#`s.
std::vector<std::string_view> MarkdownHeadings(std::string_view text);

// The anchors that a link can name: the one that GitHub makes of each heading,
// which gets `-1`, `-2` and so on where it is taken, and each `<a id="...">`
// outside code fences.
absl::btree_set<std::string> MarkdownAnchors(std::string_view text);

// A link's target, as `[text](target)` has it.
struct MarkdownLink {
  std::string_view target;
  int line = 0;  // from 1
};

std::vector<MarkdownLink> MarkdownLinks(std::string_view text);

// The path from the root of the tree that the link to `target` in the file
// `from` names, without its `#anchor`: a target that starts with `/` starts at
// the root, and the URL of a shared rule names it by its path in bedrock.
// nullopt for another URL and for an anchor of `from` itself.
std::optional<std::string> LinkedPath(std::string_view from,
                                      std::string_view target);

}  // namespace groundrules

namespace dcfs {
// NOLINTNEXTLINE(google-build-using-namespace): they moved out of dcfs.
using namespace groundrules;
}  // namespace dcfs

#endif  // GROUNDRULES_CHECKS_MARKDOWN_TEXT_H_
