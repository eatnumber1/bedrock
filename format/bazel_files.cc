// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "format/bazel_files.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "checks/source_tree.h"
#include "weakens/command_runner.h"

namespace groundrules {
namespace {

bool IsBazelFile(std::string_view path) {
  std::string_view name = BaseName(path);
  return name.ends_with(".bazel") || name.ends_with(".bzl") ||
         name.ends_with(".BUILD") || name.starts_with("BUILD.") ||
         name == "BUILD";
}

// Runs buildifier in `mode`, one of its -mode values. Without -config=off it
// would read a .buildifier.json of the project.
absl::StatusOr<CommandResult> Buildifier(
    CommandRunner &runner, std::string_view buildifier, std::string_view mode,
    std::string_view root, const std::vector<std::string> &files) {
  std::vector<std::string> argv = {std::string(buildifier), "-config=off",
                                   absl::StrCat("-mode=", mode)};
  for (const std::string &file : files) {
    argv.push_back(absl::StrCat(root, "/", file));
  }
  return runner.Run(argv);
}

}  // namespace

std::vector<std::string> BazelFiles(const SourceTree &tree) {
  std::vector<std::string> files;
  for (const SourceFile &file : FilesOf(tree, IsBazelFile)) {
    if (absl::StrContains(absl::StrCat("/", file.path), "/testdata/")) continue;
    files.push_back(file.path);
  }
  return files;
}

absl::StatusOr<std::vector<std::string>> UnformattedBazelFiles(
    CommandRunner &runner, std::string_view buildifier, std::string_view root,
    const std::vector<std::string> &files) {
  // Without a file it would read standard input.
  if (files.empty()) return std::vector<std::string>();
  ASSIGN_OR_RETURN(CommandResult result,
                   Buildifier(runner, buildifier, "check", root, files));
  absl::btree_set<std::string> unformatted;
  std::string below = absl::StrCat(root, "/");
  for (std::string_view line : absl::StrSplit(result.output, '\n')) {
    if (absl::ConsumeSuffix(&line, " # reformat") &&
        absl::ConsumePrefix(&line, below)) {
      unformatted.emplace(line);
    }
  }
  if ((result.exit_code == 0) != unformatted.empty()) {
    return bedrock::InternalErrorBuilder()
           << "buildifier exited with " << result.exit_code << ": "
           << result.output;
  }
  return std::vector<std::string>(unformatted.begin(), unformatted.end());
}

absl::Status FormatBazelFiles(CommandRunner &runner,
                              std::string_view buildifier,
                              std::string_view root,
                              const std::vector<std::string> &files) {
  if (files.empty()) return absl::OkStatus();
  ASSIGN_OR_RETURN(CommandResult result,
                   Buildifier(runner, buildifier, "fix", root, files));
  if (result.exit_code == 0) return absl::OkStatus();
  return bedrock::InternalErrorBuilder()
         << "buildifier exited with " << result.exit_code << ": "
         << result.output;
}

}  // namespace groundrules
