// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// AGENTS.md, generated: its template with the text of the rules it names, so
// that each rule is written in one place, its rule file.
#ifndef GROUNDRULES_AGENTS_MD_H_
#define GROUNDRULES_AGENTS_MD_H_

#include <string>
#include <string_view>

#include "absl/container/btree_map.h"
#include "absl/status/statusor.h"
#include "groundrules/left_out.h"

namespace groundrules {

// A rule file, and where the page's reader finds it: a path in the project, or
// a URL for a rule that is shared.
struct RulePage {
  std::string contents;
  std::string link;
};

// What the line `<!-- shared rules -->` of a project's template becomes.
struct SharedPage {
  // The template of bedrock's own page. Its sections, from the first line
  // that starts with "## ", are the rules of every project.
  std::string template_text;
  // Where the page's reader finds the index of the shared rules (RulesIndex).
  std::string index_link;
  LeftOut left_out;
};

// `template_text` with each line `<!-- rule: TOPIC/NAME -->` replaced by a list
// item: the title of docs/rules/TOPIC/NAME.md with the file's link, and the
// file's sentences. `files` holds the rule files by that path.
//
// A line `<!-- shared rules -->` becomes the sections of `shared`. The rules
// that the project leaves out are listed below them, with their reasons.
//
// An error is InvalidArgument and names the rule that is not among `files`,
// cannot be read, stands twice, or is left out of a page that places it or has
// no shared rules.
absl::StatusOr<std::string> AgentsPage(
    std::string_view template_text,
    const absl::btree_map<std::string, RulePage> &files,
    const SharedPage &shared = {});

// The page that lists each of `files` under its topic, with its sentences and
// when it applies, for the rules that are not on a project's page.
absl::StatusOr<std::string> RulesIndex(
    const absl::btree_map<std::string, RulePage> &files);

}  // namespace groundrules

#endif  // GROUNDRULES_AGENTS_MD_H_
