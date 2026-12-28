// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/git_files.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_set.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "checks/source_tree.h"
#include "weakens/command_runner.h"

namespace groundrules {

absl::StatusOr<SourceTree> ReadCheckout(const std::string &root,
                                        CommandRunner &runner) {
  std::vector<std::string> argv = {
      "git",  "-C",       root,       "ls-files",
      "-z",   "--cached", "--others", "--exclude-standard",
      "--eol"};
  ASSIGN_OR_RETURN(CommandResult git, runner.Run(argv));
  if (git.exit_code != 0) {
    return bedrock::InternalErrorBuilder()
           << "git ls-files failed in " << root << ": " << git.output;
  }
  std::vector<std::string> paths;
  absl::btree_set<std::string> binaries;
  // Each is `i/<of the index> w/<of the file> attr/<attributes>`, a tab and
  // the path.
  for (std::string_view entry :
       absl::StrSplit(git.output, '\0', absl::SkipEmpty())) {
    if (!absl::StrContains(entry, '\t')) {
      return bedrock::InternalErrorBuilder() << "git ls-files said: " << entry;
    }
    std::pair<std::string_view, std::string_view> fields =
        absl::StrSplit(entry, absl::MaxSplits('\t', 1));
    auto [kinds, path] = fields;
    paths.emplace_back(path);
    if (absl::StrContains(kinds, "i/-text") ||
        absl::StrContains(kinds, "w/-text")) {
      binaries.emplace(path);
    }
  }
  ASSIGN_OR_RETURN(SourceTree tree, ReadSourceTree(root, paths));
  return SourceTree(tree.files(), std::move(binaries));
}

}  // namespace groundrules
