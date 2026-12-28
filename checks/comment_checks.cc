// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/comment_checks.h"

#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "checks/comment_text.h"
#include "checks/source_tree.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

// docs/rules/style/comments-length.md: a comment above code is ten lines or
// less.
constexpr int kMaxLines = 10;

// Whether `line` cites a line of a file, or a symbol of one of the kernel's.
bool HasCitation(std::string_view line) {
  static const absl::NoDestructor<RE2> kCitation(
      R"([\w./-]+\.[a-z]+:\d+)"
      R"(|(?:^|[^\w/.-])(?:(?:fs|mm|kernel|include/linux|include/uapi|net|ipc)"
      R"(|security|block|arch|drivers|io_uring|init|crypto|virt)"
      R"(|include/trace|include/net|include/asm-generic)/)"
      R"([A-Za-z0-9_./+-]*[A-Za-z0-9_]\.[ch])"
      R"(|Documentation/[A-Za-z0-9_./+-]*[A-Za-z0-9_]\.rst)\b:[A-Za-z_])");
  return RE2::PartialMatch(line, *kCitation);
}

// Whether a comment of these lines is too long to stand above code.
bool IsTooLong(const std::vector<std::string_view> &block) {
  // comments-length.md: up to twenty, if half of the lines cite.
  constexpr int kMaxLinesOfCitations = 20;
  int counted = 0;
  int citations = 0;
  for (std::string_view line : block) {
    if (absl::StrContains(line, "SPDX-License-Identifier") ||
        line.starts_with("#!")) {
      continue;
    }
    ++counted;
    if (HasCitation(line)) ++citations;
  }
  return counted > (citations * 2 > counted ? kMaxLinesOfCitations : kMaxLines);
}

// The words that give tests as a reason, or empty. A sentence about the test
// suite does not.
std::string_view TestReason(std::string_view comment) {
  static const absl::NoDestructor<RE2> kReason(
      R"((?i)(\bonly (?:in|for|by|used (?:in|by|for)) )"
      R"((?:the |unit |these |our )?tests?\b)"
      R"(|\btest[- ]only\b|\bfor testing\b)"
      R"(|\b(?:so|in order) (?:that )?(?:a |the |unit )?tests? )"
      R"((?:can|may|could|are|is)\b)"
      R"(|\ba tests? that\b|For[T]est|_for[_]test))");
  static const absl::NoDestructor<RE2> kSaysFor(
      R"((?i)\b(for (?:the |unit |these |our )?tests?)\b(\s+suite)?)");
  std::string_view found;
  if (RE2::PartialMatch(comment, *kReason, &found)) return found;
  std::string_view suite;
  while (RE2::FindAndConsume(&comment, *kSaysFor, &found, &suite)) {
    if (suite.empty()) return found;
  }
  return "";
}

}  // namespace

std::vector<Refusal> LongCommentBlocks(std::string_view path,
                                       std::string_view text) {
  std::vector<Refusal> refusals;
  CommentLines comments = ReadComments(path, text);
  std::vector<std::string_view> block;
  int number = 0;
  for (std::string_view line : TextLines(text)) {
    ++number;
    auto comment = comments.find(number);
    if (comment != comments.end() && comment->second.alone) {
      block.push_back(comment->second.text);
      continue;
    }
    if (!absl::StripAsciiWhitespace(line).empty() && IsTooLong(block)) {
      refusals.emplace_back(
          Phrase::About(absl::StrCat(path, ":", number), "has a comment of ",
                        block.size(), " lines above it, and ", kMaxLines,
                        " are the most"),
          Phrase("cut the comment to the non-obvious why and move the longer "
                 "reasoning to a document"),
          Rule("docs/rules/style/comments-length.md"));
    }
    block.clear();
  }
  return refusals;
}

std::vector<Refusal> NoTestOnlyComments(std::string_view path,
                                        std::string_view text) {
  static const absl::NoDestructor<RE2> kName(
      R"((\w*(?:For[T]est|_for[_]test)\w*))");
  std::vector<Refusal> refusals;
  CommentLines comments = ReadComments(path, text);
  int number = 0;
  for (std::string_view line : TextLines(text)) {
    ++number;
    auto comment = comments.find(number);
    std::string_view found =
        comment == comments.end() ? "" : TestReason(comment->second.text);
    if (found.empty() && !RE2::PartialMatch(line, *kName, &found)) continue;
    refusals.emplace_back(
        Phrase::About(absl::StrCat(path, ":", number),
                      "gives tests as the reason for code (", found, ")"),
        Phrase("make the seam a feature of the class, with a production "
               "default, described in production terms"),
        Rule("docs/rules/style/no-test-only-things.md"));
  }
  return refusals;
}

std::vector<Refusal> StepNumbersInComments(std::string_view path,
                                           std::string_view text) {
  static const absl::NoDestructor<RE2> kStep(
      R"(\b([Ss]teps?\s+\d+\.\d+[a-z]?)\b)");
  std::vector<Refusal> refusals;
  for (const auto &[number, line] : ReadComments(path, text)) {
    std::string_view found;
    if (!RE2::PartialMatch(line.text, *kStep, &found)) continue;
    refusals.emplace_back(
        Phrase::About(absl::StrCat(path, ":", number),
                      "names a step of a plan in a comment (", found, ")"),
        Phrase("delete the step number from the comment; the commit names the "
               "step"),
        Rule("docs/rules/style/no-step-numbers-in-comments.md"));
  }
  return refusals;
}

}  // namespace groundrules
