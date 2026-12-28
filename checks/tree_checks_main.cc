// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs every check of this directory on the files of a checkout that git tracks
// or that are new and not ignored:
//
//   bazel run @bedrock//checks:tree_checks -- [--exceptions=LIST]
//       [--workspace=DIR]
//
// LIST is the project's list of exceptions (exceptions.h), by its path in the
// project: without the flag, source_checks.txt if there is one. A Bazel module
// below the root is a project of its own, and is left out. The BUILD file gives
// the paths of the shared rule files, which a rule of the project may link.
//
// The exit code is 0 if nothing is refused, 3 if something is, and 2 if the
// checks could not be made.

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/environment.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/whole_file.h"
#include "checks/check_names.h"
#include "checks/exceptions.h"
#include "checks/git_files.h"
#include "checks/module_pins.h"
#include "checks/source_tree.h"
#include "checks/tree_checks.h"
#include "format/bazel_files.h"
#include "groundrules/refusal.h"
#include "weakens/command_runner.h"
#include "weakens/process_runner.h"

// NOLINTBEGIN(misc-use-internal-linkage): the flag objects ABSL_FLAG defines
// are looked up by name from other translation units
// (absl::FindCommandLineFlag).
ABSL_FLAG(std::string, exceptions, "",
          "The project's list of exceptions, by its path in the project "
          "(default: source_checks.txt, if it is there).");
ABSL_FLAG(std::string, workspace, "",
          "The checkout to read (default: $BUILD_WORKSPACE_DIRECTORY, which "
          "`bazel run` sets).");
ABSL_FLAG(std::string, buildifier, "", "The program (the BUILD file sets it).");
// NOLINTEND(misc-use-internal-linkage)

namespace {

// The exit codes: a file is refused, and the checks could not be made.
constexpr int kRefused = 3;
constexpr int kNoVerdict = 2;

constexpr std::string_view kRules = "docs/rules/";

// The rule files at `paths`, by their paths in bedrock.
absl::StatusOr<groundrules::SourceTree> SharedRules(
    const std::vector<std::string_view> &paths) {
  groundrules::SourceTree::Files files;
  for (std::string_view path : paths) {
    size_t begin = path.rfind(kRules);
    if (begin == std::string_view::npos) {
      return bedrock::InvalidArgumentErrorBuilder()
             << path << " is no rule file, below " << kRules;
    }
    ASSIGN_OR_RETURN(files[std::string(path.substr(begin))],
                     bedrock::ReadFileToString(path));
  }
  return groundrules::SourceTree(std::move(files));
}

// The rows of the list `path` of the checkout `root`, or of source_checks.txt,
// which it may do without, if `path` is empty.
absl::StatusOr<std::vector<groundrules::Exception>> Exceptions(
    std::string_view root, std::string path) {
  if (path.empty()) {
    path = "source_checks.txt";
    if (absl::IsNotFound(
            bedrock::syscalls::stat(absl::StrCat(root, "/", path)).status())) {
      return std::vector<groundrules::Exception>();
    }
  }
  ASSIGN_OR_RETURN(std::string text,
                   bedrock::ReadFileToString(absl::StrCat(root, "/", path)));
  ASSIGN_OR_RETURN(
      std::vector<groundrules::Exception> rows,
      groundrules::ParseExceptions(text, groundrules::CheckNames()),
      _.SetPrepend() << path << ": ");
  return rows;
}

// The files of `tree`, the checkout at `root`, that buildifier would change.
absl::StatusOr<groundrules::ProgramCheck> BazelFormat(
    groundrules::CommandRunner &runner, const std::string &root,
    const groundrules::SourceTree &tree) {
  ASSIGN_OR_RETURN(std::vector<std::string> unformatted,
                   groundrules::UnformattedBazelFiles(
                       runner, absl::GetFlag(FLAGS_buildifier), root,
                       groundrules::BazelFiles(tree)));
  groundrules::ProgramCheck check = {.name = groundrules::kBazelFormat,
                                     .refusals = {}};
  for (const std::string &path : unformatted) {
    check.refusals.push_back(
        {.path = path,
         .refusal = groundrules::Refusal(
             groundrules::Phrase::About(path, "is not as buildifier writes it"),
             groundrules::Phrase("run `bazel run @bedrock//format`"),
             groundrules::Rule("docs/rules/style/bazel-style.md"))});
  }
  return check;
}

absl::StatusOr<std::vector<groundrules::Refusal>> Check(
    const std::vector<std::string_view> &shared_rules) {
  ASSIGN_OR_RETURN(auto environment, bedrock::ReadEnvironment());
  std::string root = absl::GetFlag(FLAGS_workspace);
  if (root.empty()) root = environment["BUILD_WORKSPACE_DIRECTORY"];
  if (root.empty()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "run this with `bazel run`, or give --workspace";
  }
  ASSIGN_OR_RETURN(groundrules::SourceTree shared, SharedRules(shared_rules));
  ASSIGN_OR_RETURN(std::vector<groundrules::Exception> exceptions,
                   Exceptions(root, absl::GetFlag(FLAGS_exceptions)));
  groundrules::ProcessRunner runner(environment["PATH"]);
  ASSIGN_OR_RETURN(groundrules::SourceTree tree,
                   groundrules::ReadCheckout(root, runner));
  groundrules::ProgramCheck module_pins = {
      .name = groundrules::kModulePins,
      .refusals = groundrules::ModulePins(tree)};
  tree = groundrules::WithoutNestedModules(tree);
  ASSIGN_OR_RETURN(groundrules::ProgramCheck bazel_format,
                   BazelFormat(runner, root, tree));
  return groundrules::TreeChecks(
      tree, shared, exceptions,
      {std::move(bazel_format), std::move(module_pins)});
}

}  // namespace

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::vector<std::string_view> shared_rules;
  for (std::string_view argument : absl::ParseCommandLine(argc, argv)) {
    shared_rules.push_back(argument);
  }
  shared_rules.erase(shared_rules.begin());  // the program's own name
  absl::StatusOr<std::vector<groundrules::Refusal>> refusals =
      Check(shared_rules);
  if (!refusals.ok()) {
    absl::FPrintF(stderr, "tree_checks: %s\n", refusals.status().ToString());
    return kNoVerdict;
  }
  absl::PrintF("%s", groundrules::Report(*refusals));
  return refusals->empty() ? 0 : kRefused;
}
