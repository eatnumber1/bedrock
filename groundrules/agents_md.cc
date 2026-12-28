// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/agents_md.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "groundrules/rule_check.h"
#include "groundrules/rule_file.h"

namespace groundrules {
namespace {

// The lines of a page: docs/rules/style/markdown-style.md.
constexpr size_t kColumns = 80;
constexpr size_t kMark = 1;  // the width of the mark of a list item

constexpr std::string_view kItemIndent = "  ";

// The length of `text` up to its first space outside backticks and brackets.
size_t PieceLength(std::string_view text) {
  bool code = false;
  bool label = false;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == ' ' && !code && !label) return i;
    if (text[i] == '`') code = !code;
    if (!code && text[i] == '[') label = true;
    if (!code && text[i] == ']') label = false;
  }
  return text.size();
}

// `text` in lines of at most kColumns, those after the first with `indent`
// before them. No line ends inside a piece, nor after the mark of the item; a
// piece longer than a line makes a longer line.
std::string Wrap(std::string_view text, std::string_view indent) {
  std::string wrapped;
  size_t column = 0;  // of the line that is being filled
  while (!text.empty()) {
    size_t length = PieceLength(text);
    if (column > kMark && column + 1 + length > kColumns) {
      absl::StrAppend(&wrapped, "\n", indent);
      column = indent.size();
    } else if (!wrapped.empty()) {
      absl::StrAppend(&wrapped, " ");
      ++column;
    }
    absl::StrAppend(&wrapped, text.substr(0, length));
    column += length;
    text.remove_prefix(length);
    absl::ConsumePrefix(&text, " ");
  }
  return wrapped;
}

// The path of the rule file that `line` of a template names. Empty if it names
// none.
std::string NamedRule(std::string_view line) {
  if (!absl::ConsumePrefix(&line, "<!-- rule: ") ||
      !absl::ConsumeSuffix(&line, " -->")) {
    return "";
  }
  return absl::StrCat("docs/rules/", line, ".md");
}

// A rule as the pages quote it.
struct Quoted {
  RuleFile rule;
  std::string link;  // its title, linked to its file
};

absl::StatusOr<Quoted> Quote(
    std::string_view path,
    const absl::btree_map<std::string, RulePage> &files) {
  auto file = files.find(path);
  if (file == files.end()) {
    return bedrock::InvalidArgumentErrorBuilder() << path << " is no rule file";
  }
  ASSIGN_OR_RETURN(RuleFile rule, ParseRuleFile(file->second.contents),
                   _.SetPrepend() << path << ": ");
  auto title = rule.values.find("title");
  if (title == rule.values.end()) {
    return bedrock::InvalidArgumentErrorBuilder() << path << " has no title";
  }
  std::string link =
      absl::StrCat("[", title->second, "](", file->second.link, ")");
  return Quoted{.rule = std::move(rule), .link = std::move(link)};
}

// The list item of `quoted`: its link and its sentences.
std::string Item(const Quoted &quoted) {
  return absl::StrCat("- ", quoted.link, ": ",
                      absl::StrJoin(RuleSentences(quoted.rule), " "));
}

// The lines of a page, and the rules that stand on it.
struct Page {
  std::vector<std::string> lines;
  absl::btree_set<std::string> placed;
};

// Adds `line` of a template to `page`: the item of the rule that it names, or
// the line itself.
absl::Status AddLine(std::string_view line,
                     const absl::btree_map<std::string, RulePage> &files,
                     Page &page) {
  std::string path = NamedRule(line);
  if (path.empty()) {
    page.lines.emplace_back(line);
    return absl::OkStatus();
  }
  if (!page.placed.insert(path).second) {
    return bedrock::InvalidArgumentErrorBuilder() << path << " stands twice";
  }
  ASSIGN_OR_RETURN(Quoted quoted, Quote(path, files));
  page.lines.push_back(Wrap(Item(quoted), kItemIndent));
  return absl::OkStatus();
}

// Adds the sections of `shared` to `page`, then what is not in them.
absl::Status AddShared(const SharedPage &shared,
                       const absl::btree_map<std::string, RulePage> &files,
                       Page &page) {
  size_t sections = shared.template_text.find("\n## ");
  if (sections == std::string::npos) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "the shared template has no section";
  }
  std::string_view text = shared.template_text;
  text.remove_prefix(sections + 1);
  for (std::string_view line :
       absl::StrSplit(absl::StripTrailingAsciiWhitespace(text), '\n')) {
    if (shared.left_out.contains(NamedRule(line))) continue;
    RETURN_IF_ERROR(AddLine(line, files, page));
  }
  page.lines.insert(page.lines.end(), {"", "## The other shared rules", ""});
  page.lines.push_back(Wrap(
      absl::StrCat("[The index](", shared.index_link,
                   ") has every shared rule, also those that are not on this "
                   "page. Look there for the rules of what you are about to "
                   "do."),
      ""));
  if (shared.left_out.empty()) return absl::OkStatus();
  page.lines.insert(page.lines.end(),
                    {"", "These shared rules do not hold here:", ""});
  for (const auto &[path, reason] : shared.left_out) {
    ASSIGN_OR_RETURN(Quoted quoted, Quote(path, files));
    page.lines.push_back(
        Wrap(absl::StrCat("- ", quoted.link, ": ", reason), kItemIndent));
  }
  return absl::OkStatus();
}

}  // namespace

absl::StatusOr<std::string> AgentsPage(
    std::string_view template_text,
    const absl::btree_map<std::string, RulePage> &files,
    const SharedPage &shared) {
  Page page;
  bool has_shared = false;
  for (std::string_view line : absl::StrSplit(template_text, '\n')) {
    if (line == "<!-- shared rules -->") {
      has_shared = true;
      RETURN_IF_ERROR(AddShared(shared, files, page));
    } else {
      RETURN_IF_ERROR(AddLine(line, files, page));
    }
  }
  for (const auto &[path, reason] : shared.left_out) {
    if (!has_shared || page.placed.contains(path)) {
      return bedrock::InvalidArgumentErrorBuilder()
             << path << " is left out, but the template "
             << (has_shared ? "names it" : "has no line <!-- shared rules -->");
    }
  }
  return absl::StrJoin(page.lines, "\n");
}

absl::StatusOr<std::string> RulesIndex(
    const absl::btree_map<std::string, RulePage> &files) {
  std::string index =
      "<!-- Generated by //:rules_index from the rule files; do not edit. -->\n"
      "\n# The shared rules\n";
  std::string_view last_topic;
  for (const auto &[path, page] : files) {
    std::string_view topic = path;
    absl::ConsumePrefix(&topic, "docs/rules/");
    topic = topic.substr(0, topic.find('/'));
    if (topic != last_topic) absl::StrAppend(&index, "\n## ", topic, "\n\n");
    last_topic = topic;
    ASSIGN_OR_RETURN(Quoted quoted, Quote(path, files));
    std::string item = Item(quoted);
    if (auto when = quoted.rule.values.find("applies_when");
        when != quoted.rule.values.end()) {
      absl::StrAppend(&item, " When: ", when->second);
    }
    absl::StrAppend(&index, Wrap(item, kItemIndent), "\n");
  }
  return index;
}

}  // namespace groundrules
