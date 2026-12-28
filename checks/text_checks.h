// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The checks of the form of a text. Each has a refusal for each line of `text`,
// the contents of the file `path`, that breaks its rule. Of a page that a
// program generates only LongLines and SplitCodeSpans say anything: the rule
// files that it is made from are not read for those.
#ifndef GROUNDRULES_CHECKS_TEXT_CHECKS_H_
#define GROUNDRULES_CHECKS_TEXT_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// Every character is ASCII (docs/rules/style/ascii-only.md).
std::vector<Refusal> AsciiOnly(std::string_view path, std::string_view text);

// Nothing stands behind the block `if __name__ == "__main__":` of a Python
// file. main() has exited by then, so a test there never runs
// (docs/rules/style/python-style.md).
std::vector<Refusal> CodeAfterMain(std::string_view path,
                                   std::string_view text);

// The text says neither I, we, our nor us, outside code and quotes
// (docs/rules/style/no-first-person-in-reference-docs.md).
std::vector<Refusal> FirstPersonInDocs(std::string_view path,
                                       std::string_view text);

// No line is over 80 columns, but for a table, a fence or a link's definition
// of Markdown, and a line that one long word makes long. The rule is that of
// the file's language.
std::vector<Refusal> LongLines(std::string_view path, std::string_view text);

// Markdown has `-` for its bullets and a language on each code fence
// (docs/rules/style/markdown-style.md).
std::vector<Refusal> MarkdownForm(std::string_view path, std::string_view text);

// No code span of Markdown runs over a line break
// (docs/rules/style/markdown-style.md).
std::vector<Refusal> SplitCodeSpans(std::string_view path,
                                    std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_TEXT_CHECKS_H_
