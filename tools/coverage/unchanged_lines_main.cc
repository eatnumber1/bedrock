// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The lines of a range that change no behaviour (unchanged_lines.h):
//
//   unchanged_lines --base=REV --head=REV [--namespace=NAME]
//       [--workspace=DIR]
//
// It prints the rows of FormatUnchangedRows: `file ADDED NAME` for each file
// the range changes with lines, and `unchanged LINE NAME` for each of its
// lines that change no behaviour or hold no code. NAME of --namespace is the
// project's namespace. The repository is the current directory unless DIR is
// given. It exits with 2 for wrong arguments and for a git that failed.
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "bedrock/environment.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "tools/coverage/git_range.h"
#include "tools/coverage/unchanged_lines.h"

namespace {

absl::StatusOr<std::string> Rows(std::span<const std::string> arguments) {
  bedrock::GitRange range;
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
      return bedrock::InvalidArgumentErrorBuilder()
             << "no such option: " << argument;
    }
    *option->second = parts.second;
  }
  // A revision that starts with `-` would be an option of git.
  for (std::string_view revision : {range.base, range.head}) {
    if (revision.empty() || revision.starts_with('-')) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "--base=REV and --head=REV are needed";
    }
  }
  using Environment = absl::flat_hash_map<std::string, std::string>;
  ASSIGN_OR_RETURN(Environment environment, bedrock::ReadEnvironment());
  using FileLines = absl::btree_map<std::string, bedrock::AddedLines>;
  ASSIGN_OR_RETURN(FileLines files,
                   bedrock::AddedLinesOfRange(
                       range, [&](const std::vector<std::string> &command) {
                         return bedrock::RunGit(workspace, environment["PATH"],
                                                command);
                       }));
  return bedrock::FormatUnchangedRows(files);
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> argv_span =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::vector<std::string> arguments(argv_span.begin(), argv_span.end());
  absl::StatusOr<std::string> rows = Rows(arguments);
  if (!rows.ok()) {
    absl::FPrintF(stderr, "unchanged_lines: %s\n", rows.status().ToString());
    return 2;
  }
  absl::PrintF("%s", *rows);
  return 0;
}
