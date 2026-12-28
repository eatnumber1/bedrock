// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/rule_links.h"

#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/strings/str_cat.h"
#include "checks/markdown_text.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

// AGENTS.md, by which a session finds the rules, and the rules.
std::vector<SourceFile> RuleFiles(const SourceTree &tree) {
  return FilesOf(tree, [](std::string_view path) {
    static const absl::NoDestructor<RE2> kRuleFile(
        R"(AGENTS\.md|docs/rules/[^/]+/[^/_][^/]*\.md)");
    return RE2::FullMatch(path, *kRuleFile);
  });
}

// `text` with an empty line for each line in a code fence.
std::string WithoutFences(std::string_view text) {
  std::string prose;
  for (const MarkdownLine &line : MarkdownLines(text)) {
    absl::StrAppend(&prose, line.fenced ? "" : line.text, "\n");
  }
  return prose;
}

// The targets of the definitions, `[name]: target`, of reference links.
std::vector<MarkdownLink> LinkDefinitions(std::string_view text) {
  static const absl::NoDestructor<RE2> kDefinition(R"(^\[[^\]]+\]:\s+(\S+))");
  std::vector<MarkdownLink> links;
  int number = 0;
  for (std::string_view line : TextLines(text)) {
    ++number;
    std::string_view target;
    if (RE2::PartialMatch(line, *kDefinition, &target)) {
      links.push_back({.target = target, .line = number});
    }
  }
  return links;
}

}  // namespace

std::vector<TreeRefusal> RuleLinks(const SourceTree &tree) {
  std::vector<TreeRefusal> refusals;
  for (const SourceFile &file : RuleFiles(tree)) {
    std::string prose = WithoutFences(file.text);
    std::vector<MarkdownLink> links = MarkdownLinks(prose);
    absl::c_move(LinkDefinitions(prose), std::back_inserter(links));
    for (const MarkdownLink &link : links) {
      std::optional<std::string> path = LinkedPath(file.path, link.target);
      if (!path.has_value() || tree.IsFile(*path) || tree.IsDirectory(*path)) {
        continue;
      }
      refusals.push_back(
          {.path = file.path,
           .refusal =
               Refusal(Phrase::About(absl::StrCat(file.path, ":", link.line),
                                     "links ", *path, ", which does not exist"),
                       Phrase("link the file's new path, or drop the link"),
                       Rule("docs/rules/style/mechanize-rules.md"))});
    }
  }
  return refusals;
}

}  // namespace groundrules
