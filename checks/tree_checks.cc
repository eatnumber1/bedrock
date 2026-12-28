// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/tree_checks.h"

#include <array>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "checks/check_names.h"
#include "checks/comment_names.h"
#include "checks/exceptions.h"
#include "checks/licence_checks.h"
#include "checks/line_citations.h"
#include "checks/rule_links.h"
#include "checks/source_checks.h"
#include "checks/source_checks_on.h"
#include "checks/source_tree.h"
#include "checks/testonly_friends.h"
#include "checks/third_party_readmes.h"
#include "checks/tree_refusal.h"
#include "checks/warning_checks.h"
#include "groundrules/refusal.h"

namespace groundrules {
namespace {

struct TreeCheck {
  std::string_view name;
  std::vector<TreeRefusal> (*run)(const SourceTree &tree);
};

// Every check that reads the tree. A project has a new one of this list with
// its next pin.
constexpr std::array kChecks = {
    TreeCheck{.name = kCommentNames, .run = CommentNames},
    TreeCheck{.name = kNoTestonlyFriends, .run = NoTestonlyFriends},
    TreeCheck{.name = kRepoLineCitations, .run = RepoLineCitations},
    TreeCheck{.name = kRuleLinks, .run = RuleLinks},
    TreeCheck{.name = kSourceChecksOn, .run = SourceChecksOn},
    TreeCheck{.name = kSpdxLicenses, .run = SpdxLicenses},
    TreeCheck{.name = kThirdPartyReadmes, .run = ThirdPartyReadmes},
    TreeCheck{.name = kWarningSuppressions, .run = WarningSuppressions},
};

// `tree` with the files of `shared`. A file of the tree goes before a shared
// one of its path.
SourceTree With(const SourceTree &tree, const SourceTree &shared) {
  SourceTree::Files files = tree.files();
  files.insert(shared.files().begin(), shared.files().end());
  return SourceTree(std::move(files), tree.binaries());
}

}  // namespace

std::vector<Refusal> TreeChecks(const SourceTree &tree,
                                const SourceTree &shared,
                                const std::vector<Exception> &exceptions,
                                std::vector<ProgramCheck> programs) {
  std::vector<Refusal> refusals;
  for (const Exception &row : exceptions) {
    if (row.path == kEveryFile || tree.IsFile(row.path)) continue;
    refusals.emplace_back(
        Phrase::About(row.path, "is in the list of exceptions, for ", row.check,
                      ", and is no file"),
        Phrase("take the row out, or give it the file's new path"),
        Rule("docs/rules/process/test-weakening.md"));
  }
  SourceTree all = With(tree, shared);
  std::vector<ProgramCheck> checks = std::move(programs);
  for (const TreeCheck &check : kChecks) {
    checks.push_back({.name = check.name, .refusals = check.run(all)});
  }
  for (ProgramCheck &check : checks) {
    absl::btree_map<std::string, std::vector<Refusal>> found;
    // A file with a row is asked for even if nothing is found in it.
    for (const Exception &row : exceptions) {
      if (row.check == check.name && tree.IsFile(row.path)) found[row.path];
    }
    for (TreeRefusal &refusal : check.refusals) {
      // What the shared files break is bedrock's own to mend.
      if (shared.IsFile(refusal.path) && !tree.IsFile(refusal.path)) continue;
      found[refusal.path].push_back(std::move(refusal.refusal));
    }
    for (auto &[path, of_file] : found) {
      absl::c_move(
          AfterExceptions(check.name, path, std::move(of_file), exceptions),
          std::back_inserter(refusals));
    }
  }
  for (const SourceFile &file : FilesOf(tree, [&tree](std::string_view path) {
         return !tree.binaries().contains(path);
       })) {
    absl::c_move(SourceChecks(file.path, file.text, exceptions),
                 std::back_inserter(refusals));
  }
  return refusals;
}

}  // namespace groundrules
