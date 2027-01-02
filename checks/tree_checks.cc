// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/tree_checks.h"

#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/functional/function_ref.h"
#include "checks/binary_files.h"
#include "checks/check_names.h"
#include "checks/cited_files.h"
#include "checks/comment_names.h"
#include "checks/exceptions.h"
#include "checks/licence_checks.h"
#include "checks/line_citations.h"
#include "checks/repo_env_lines.h"
#include "checks/rule_links.h"
#include "checks/rule_shell.h"
#include "checks/source_checks.h"
#include "checks/source_checks_on.h"
#include "checks/source_tree.h"
#include "checks/starlark_refusals.h"
#include "checks/style_calls.h"
#include "checks/test_tiers.h"
#include "checks/testonly_friends.h"
#include "checks/third_party_readmes.h"
#include "checks/totw_citations.h"
#include "checks/tree_refusal.h"
#include "checks/twin_tests.h"
#include "checks/uncached_tests.h"
#include "checks/unrun_tests.h"
#include "checks/warning_checks.h"
#include "groundrules/refusal.h"

namespace groundrules {
namespace {

struct TreeCheck {
  std::string_view name;
  absl::FunctionRef<std::vector<TreeRefusal>(const SourceTree &tree)> run;
};

// Every check that reads the tree. A project has a new one of this list with
// its next pin.
std::vector<TreeCheck> Checks() {
  return {
      TreeCheck{.name = kBinaryFiles, .run = BinaryFiles},
      TreeCheck{.name = kCitedFiles, .run = CitedFiles},
      TreeCheck{.name = kCommentNames, .run = CommentNames},
      TreeCheck{.name = kExplicitTestTier, .run = ExplicitTestTier},
      TreeCheck{.name = kFailTakesRefusals, .run = FailTakesRefusals},
      TreeCheck{.name = kKernelCitationForm, .run = KernelCitationForm},
      TreeCheck{.name = kNoTestonlyFriends, .run = NoTestonlyFriends},
      TreeCheck{.name = kRefusalClause, .run = RefusalClause},
      TreeCheck{.name = kRepoEnvLines, .run = RepoEnvLines},
      TreeCheck{.name = kRepoLineCitations, .run = RepoLineCitations},
      TreeCheck{.name = kRuleLinks, .run = RuleLinks},
      TreeCheck{.name = kShellInRules, .run = ShellInRules},
      TreeCheck{.name = kSourceChecksOn, .run = SourceChecksOn},
      TreeCheck{.name = kSpdxLicenses, .run = SpdxLicenses},
      TreeCheck{.name = kStyleFindingsLast, .run = StyleFindingsLast},
      TreeCheck{.name = kThirdPartyReadmes, .run = ThirdPartyReadmes},
      TreeCheck{.name = kTotwCitations, .run = TotwCitations},
      TreeCheck{.name = kTwinTests, .run = TwinTests},
      TreeCheck{.name = kUncachedTests, .run = UncachedTests},
      TreeCheck{.name = kUnrunTests, .run = UnrunTests},
      TreeCheck{.name = kWarningSuppressions, .run = WarningSuppressions},
  };
}

// `tree` with the files of `shared`. A file of the tree goes before a shared
// one of its path.
SourceTree With(const SourceTree &tree, const SourceTree &shared) {
  SourceTree::Files files = tree.files();
  files.insert(shared.files().begin(), shared.files().end());
  return SourceTree(std::move(files), tree.binaries(), tree.nested());
}

// A row for a file that is not there.
std::vector<Refusal> RowsWithoutAFile(
    const SourceTree &tree, const std::vector<Exception> &exceptions) {
  std::vector<Refusal> refusals;
  for (const Exception &row : exceptions) {
    if (row.path == kEveryFile || tree.IsFile(row.path)) continue;
    refusals.emplace_back(
        Phrase::About(row.path, "is in the list of exceptions, for ", row.check,
                      ", and is no file"),
        Phrase("take the row out, or give it the file's new path"),
        Rule("docs/rules/process/test-weakening.md"));
  }
  return refusals;
}

// What `check` found in `tree`, which may link the files of `shared`, by file.
absl::btree_map<std::string, std::vector<Refusal>> FoundByFile(
    ProgramCheck check, const SourceTree &tree, const SourceTree &shared,
    const std::vector<Exception> &exceptions) {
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
  return found;
}

}  // namespace

std::vector<Refusal> TreeChecks(const SourceTree &tree,
                                const SourceTree &shared,
                                const std::vector<Exception> &exceptions,
                                std::vector<ProgramCheck> programs) {
  std::vector<Refusal> refusals = RowsWithoutAFile(tree, exceptions);
  SourceTree all = With(tree, shared);
  std::vector<ProgramCheck> checks = std::move(programs);
  for (const TreeCheck &check : Checks()) {
    checks.push_back({.name = check.name, .refusals = check.run(all)});
  }
  for (ProgramCheck &check : checks) {
    std::string_view name = check.name;
    for (auto &[path, of_file] :
         FoundByFile(std::move(check), tree, shared, exceptions)) {
      absl::c_move(AfterExceptions(name, path, std::move(of_file), exceptions),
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
