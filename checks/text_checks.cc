// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/text_checks.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "checks/comment_text.h"
#include "checks/markdown_text.h"
#include "checks/source_tree.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

constexpr Rule kMarkdownStyle("docs/rules/style/markdown-style.md");
constexpr Rule kPythonStyle("docs/rules/style/python-style.md");

// Nobody edits a page that is generated.
Literal FixOf(std::string_view text, Literal fix) {
  return IsGeneratedPage(text)
             ? Literal(
                   "mend the line in the file that the page is made from, "
                   "and generate the page again")
             : fix;
}

// What a check says of each line that it refuses.
struct Breach {
  Literal what;
  Literal fix;
  Rule rule;
};

std::vector<Refusal> RefuseLines(std::string_view path,
                                 const std::vector<int> &lines,
                                 const Breach &breach) {
  std::vector<Refusal> refusals;
  refusals.reserve(lines.size());
  for (int line : lines) {
    refusals.emplace_back(
        Phrase::About(absl::StrCat(path, ":", line), breach.what),
        Phrase(breach.fix), breach.rule);
  }
  return refusals;
}

// The characters of `line`, which is UTF-8: every byte but a continuation byte
// starts one.
size_t Columns(std::string_view line) {
  // RFC 3629, section 3: a continuation byte is 10xxxxxx.
  constexpr unsigned kTopBits = 0xC0;
  constexpr unsigned kContinuation = 0x80;  // the same
  return static_cast<size_t>(absl::c_count_if(line, [](char c) {
    return (static_cast<unsigned char>(c) & kTopBits) != kContinuation;
  }));
}

bool IsLongLine(std::string_view line) {
  // docs/rules/style/markdown-style.md.
  constexpr size_t kMaxColumns = 80;
  // A word this long, such as a URL, cannot be broken.
  constexpr size_t kUnbreakableWord = 20;
  size_t columns = Columns(line);
  if (columns <= kMaxColumns) return false;
  size_t longest = 0;
  for (std::string_view word :
       absl::StrSplit(line, absl::ByAnyChar(" \t"), absl::SkipEmpty())) {
    longest = std::max(longest, Columns(word));
  }
  return longest < kUnbreakableWord || columns - longest > kMaxColumns;
}

std::vector<int> LongLinesOf(std::string_view text) {
  std::vector<int> found;
  int number = 0;
  for (std::string_view line : TextLines(text)) {
    ++number;
    if (IsLongLine(line)) found.push_back(number);
  }
  return found;
}

std::vector<int> LongLinesOfMarkdown(std::string_view text) {
  static const absl::NoDestructor<RE2> kLinkDefinition(R"(^\s*\[[^\]]+\]:\s)");
  std::vector<int> found;
  int number = 0;
  for (const MarkdownLine &line : MarkdownLines(text)) {
    ++number;
    if (line.fenced || line.text.starts_with('|') || !IsLongLine(line.text) ||
        RE2::PartialMatch(line.text, *kLinkDefinition)) {
      continue;
    }
    found.push_back(number);
  }
  return found;
}

// The rule that holds the lines of `path` to 80 columns.
Rule LongLineRule(std::string_view path) {
  if (path.ends_with(".md")) return kMarkdownStyle;
  if (path.ends_with(".py")) return kPythonStyle;
  if (path.ends_with(".sh")) {
    return Rule("docs/rules/style/host-scripts-bash.md");
  }
  return Rule("docs/rules/style/bazel-style.md");
}

}  // namespace

std::vector<Refusal> AsciiOnly(std::string_view path, std::string_view text) {
  if (IsGeneratedPage(text)) return {};
  std::vector<int> found;
  int number = 0;
  for (std::string_view line : TextLines(text)) {
    ++number;
    if (!absl::c_all_of(line, absl::ascii_isascii)) found.push_back(number);
  }
  return RefuseLines(
      path, found,
      {.what = "has a character that is not ASCII",
       .fix = "replace it with ASCII (a comment's dash is ` -- `)",
       .rule = Rule("docs/rules/style/ascii-only.md")});
}

std::vector<Refusal> CodeAfterMain(std::string_view path,
                                   std::string_view text) {
  static const absl::NoDestructor<RE2> kMainBlock(
      R"(^if\s*\(?\s*__name__\s*==\s*["']__main__["'])");
  // What starts a line outside every block, and is not the end of a call or of
  // a string.
  static const absl::NoDestructor<RE2> kStatement(R"re(^[^\s)\]}"'])re");
  std::string with_strings = WithoutCommentsOf(path, text);
  std::string code = CodeOf(path, text);
  std::vector<std::string_view> lines = TextLines(with_strings);
  size_t number = 0;
  bool is_behind = false;
  for (std::string_view line : TextLines(code)) {
    if (is_behind && RE2::PartialMatch(line, *kStatement)) {
      return RefuseLines(
          path, {static_cast<int>(number) + 1},
          {.what = "is code after the `if __name__ == \"__main__\":` block: "
                   "main() has exited by then, so a test here never runs",
           .fix = "move that block to the end of the file",
           .rule = kPythonStyle});
    }
    is_behind = is_behind || RE2::PartialMatch(lines[number], *kMainBlock);
    ++number;
  }
  return {};
}

std::vector<Refusal> FirstPersonInDocs(std::string_view path,
                                       std::string_view text) {
  if (IsGeneratedPage(text)) return {};
  return RefuseLines(
      path, FirstPersonLines(text),
      {.what = "is in the first person",
       .fix = "rewrite the sentence without I, we, our or us",
       .rule = Rule("docs/rules/style/no-first-person-in-reference-docs.md")});
}

std::vector<Refusal> LongLines(std::string_view path, std::string_view text) {
  return RefuseLines(
      path,
      path.ends_with(".md") ? LongLinesOfMarkdown(text) : LongLinesOf(text),
      {.what = "is over 80 columns",
       .fix = FixOf(text, "wrap the line to 80 columns"),
       .rule = LongLineRule(path)});
}

std::vector<Refusal> MarkdownForm(std::string_view path,
                                  std::string_view text) {
  if (IsGeneratedPage(text)) return {};
  return RefuseLines(
      path, MarkdownFormProblemLines(text),
      {.what = "has a bullet that is not `-`, or opens a code fence that names "
               "no language",
       .fix = "use `-` for a bullet and name the language of each opening code "
              "fence (`text` for output)",
       .rule = kMarkdownStyle});
}

std::vector<Refusal> SplitCodeSpans(std::string_view path,
                                    std::string_view text) {
  return RefuseLines(path, SplitCodeSpanLines(text),
                     {.what = "begins a code span that a line break splits",
                      .fix = FixOf(text, "join the code span onto one line"),
                      .rule = kMarkdownStyle});
}

}  // namespace groundrules
