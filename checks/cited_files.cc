// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/cited_files.h"

#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/strip.h"
#include "checks/comment_text.h"
#include "checks/kernel_paths.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

bool IsRead(std::string_view path) {
  static const absl::NoDestructor<RE2> kLeftOut(
      R"((?:docs/plan|third_party)/.*)"
      R"(|(?:.*/)?(?:testdata|fixtures|captures)/.*)"
      R"(|(?:checks|commits|format|groundrules|grows|tools|weakens)/)"
      R"(.*_test\.\w+)");
  return (HasKnownComments(path) || path.ends_with(".md")) &&
         !RE2::FullMatch(path, *kLeftOut);
}

// Whether the path of a file of `tree`, or of a module below it, begins with
// `beginning`.
bool IsThere(const SourceTree &tree, std::string_view beginning) {
  auto next = tree.files().lower_bound(beginning);
  if (next != tree.files().end() && next->first.starts_with(beginning)) {
    return true;
  }
  auto nested = tree.nested().lower_bound(beginning);
  return nested != tree.nested().end() && nested->starts_with(beginning);
}

// The files and the directories of `tree` that `line` names.
std::vector<std::string_view> MentionsIn(const SourceTree &tree,
                                         std::string_view line) {
  // What is before the path tells ours from a label (//tools), a path of a
  // guest (/test) and one of another tree (linux/tools); only the target of a
  // link of a page is ours with a slash first. Of a link to bedrock only a rule
  // is among the files that a project shares.
  static const absl::NoDestructor<RE2> kMention(
      R"re((?:(?:^|[\s(\["'`|,;=]|\]\(/)([\w.+-]+/[\w./+-]*))re"
      R"re(|https://github[.]com/eatnumber1/bedrock/blob/[^/]+/)re"
      R"re((docs/rules/[\w./+-]*)))re");
  static const absl::NoDestructor<RE2> kIsPath(R"(.*/.*(?:/.*|\.\w+))");
  std::vector<std::string_view> mentions;
  std::string_view ours;
  std::string_view shared_rule;
  while (RE2::FindAndConsume(&line, *kMention, &ours, &shared_rule)) {
    std::string_view mention = ours.empty() ? shared_rule : ours;
    std::string_view top = mention.substr(0, mention.find('/'));
    while (absl::ConsumeSuffix(&mention, ".") ||
           absl::ConsumeSuffix(&mention, "/") ||
           absl::ConsumeSuffix(&mention, "-")) {
    }
    if (RE2::FullMatch(mention, *kIsPath) && tree.IsDirectory(top)) {
      mentions.push_back(mention);
    }
  }
  return mentions;
}

}  // namespace

std::vector<TreeRefusal> CitedFiles(const SourceTree &tree) {
  std::vector<TreeRefusal> refusals;
  for (const SourceFile &file : FilesOf(tree, IsRead)) {
    for (const auto &[number, line] : ReadProse(file.path, file.text)) {
      for (std::string_view mention : MentionsIn(tree, line)) {
        // A project may have a directory of a name that the kernel has too.
        if (IsThere(tree, mention) || !KernelFactsCited(mention).empty()) {
          continue;
        }
        refusals.push_back(
            {.path = file.path,
             .refusal = Refusal(
                 Phrase::About(absl::StrCat(file.path, ":", number), "names ",
                               mention, ", which is no file of this project"),
                 Phrase("name the file that took its place, or take the "
                        "mention out"),
                 Rule("docs/rules/style/cite-by-symbol.md"))});
      }
    }
  }
  return refusals;
}

}  // namespace groundrules
