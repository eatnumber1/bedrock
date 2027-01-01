// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Stands in for git and for Bazel in own_mistakes_test.cc. The file `answers`
// of the working directory has a line for each command: a text that the command
// has, the exit code (0 or 3), and the file to print, with tabs between them.
// The first line that fits is the answer. `git worktree add` makes the
// directory that it is given.
#include <sys/types.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/whole_file.h"

int main(int argc, char *argv[]) {
  std::string command =
      absl::StrJoin(bedrock::SpanOf(argv, static_cast<size_t>(argc)), " ");
  absl::StatusOr<std::string> answers = bedrock::ReadFileToString("answers");
  if (!answers.ok()) {
    absl::PrintF("%s\n", answers.status().ToString());
    return 2;
  }
  for (std::string_view line : absl::StrSplit(*answers, '\n')) {
    std::vector<std::string> fields = absl::StrSplit(line, '\t');
    // The text, the exit code and the file.
    constexpr size_t kFields = 3;
    if (fields.size() != kFields || !absl::StrContains(command, fields[0])) {
      continue;
    }
    absl::StatusOr<std::string> text = bedrock::ReadFileToString(fields[2]);
    absl::PrintF("%s", text.ok() ? *text : "");
    // argv: git worktree add --detach DIRECTORY HEAD.
    constexpr size_t kDirectory = 4;
    // Read, written and searched by its owner, as git makes one.
    constexpr mode_t kMode = 0700;
    if (absl::StrContains(command, " worktree add ")) {
      bedrock::LogIfFailed(
          bedrock::syscalls::mkdir(
              bedrock::SpanOf(argv, static_cast<size_t>(argc))[kDirectory],
              kMode),
          "the checkout, which the fake git then lacks");
    }
    // What Bazel ends with when a test failed.
    constexpr int kFailed = 3;
    return fields[1] == "0" ? 0 : kFailed;
  }
  absl::PrintF("no answer to %s\n", command);
  return 2;
}
