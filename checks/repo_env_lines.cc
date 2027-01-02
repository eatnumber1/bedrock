// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/repo_env_lines.h"

#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {

std::vector<TreeRefusal> RepoEnvLines(const SourceTree &tree) {
  static const absl::NoDestructor<RE2> kLine(
      R"(\s*([a-z-]+)(?::\S*)?\s(?:[^#]*\s)?(--repo_env[=\s][^\s#]+).*)");
  std::vector<TreeRefusal> refusals;
  for (const SourceFile &file : FilesOf(tree, [](std::string_view path) {
         return path.ends_with(".bazelrc");
       })) {
    for (std::string_view line : TextLines(file.text)) {
      std::string_view command;
      std::string_view flag;
      if (!RE2::FullMatch(line, *kLine, &command, &flag) ||
          command == "common") {
        continue;
      }
      refusals.push_back(
          {.path = file.path,
           .refusal = Refusal(
               Phrase::About(file.path, "gives `", flag, "` to `", command,
                             "` and not to `query`, so a build after a query "
                             "makes the repositories again"),
               Phrase("write `common` for `", command, "`"),
               Rule("docs/rules/style/everything-through-bazel.md"))});
    }
  }
  return refusals;
}

}  // namespace groundrules
