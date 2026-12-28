// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/coverage/unchanged_lines_command.h"

#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "bedrock/environment.h"
#include "bedrock/status.h"
#include "tools/coverage/git_range.h"
#include "tools/coverage/unchanged_lines.h"

namespace bedrock {
namespace {

absl::StatusOr<std::string> Rows(std::span<const std::string> arguments) {
  GitRange range;
  std::string workspace;
  std::pair<std::string_view, std::string *> options[] = {
      {"--base", &range.base},
      {"--head", &range.head},
      {"--namespace", &range.outer_namespace},
      {"--workspace", &workspace},
  };
  for (std::string_view argument : arguments) {
    std::pair<std::string_view, std::string> parts =
        absl::StrSplit(argument, absl::MaxSplits('=', 1));
    const auto *option = absl::c_find_if(
        options, [&](const auto &each) { return each.first == parts.first; });
    if (option == std::end(options)) {
      return InvalidArgumentErrorBuilder() << "no such option: " << argument;
    }
    *option->second = parts.second;
  }
  // A revision that starts with `-` would be an option of git.
  for (std::string_view revision : {range.base, range.head}) {
    if (revision.empty() || revision.starts_with('-')) {
      return InvalidArgumentErrorBuilder()
             << "--base=REV and --head=REV are needed";
    }
  }
  using Environment = absl::flat_hash_map<std::string, std::string>;
  ASSIGN_OR_RETURN(Environment environment, ReadEnvironment());
  using FileLines = absl::btree_map<std::string, AddedLines>;
  ASSIGN_OR_RETURN(
      FileLines files,
      AddedLinesOfRange(range, [&](const std::vector<std::string> &command) {
        return RunGit(workspace, environment["PATH"], command);
      }));
  return FormatUnchangedRows(files);
}

}  // namespace

int UnchangedLinesCommand(std::span<const std::string> arguments) {
  absl::StatusOr<std::string> rows = Rows(arguments);
  if (!rows.ok()) {
    absl::FPrintF(stderr, "unchanged_lines: %s\n", rows.status().ToString());
    return 2;
  }
  absl::PrintF("%s", *rows);
  return 0;
}

}  // namespace bedrock
