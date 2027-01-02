// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a range of commits changes, as git tells it.
#ifndef BEDROCK_TOOLS_COVERAGE_GIT_RANGE_H_
#define BEDROCK_TOOLS_COVERAGE_GIT_RANGE_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/functional/function_ref.h"
#include "absl/status/statusor.h"
#include "bedrock/subprocess.h"
#include "tools/coverage/diff_coverage.h"
#include "tools/coverage/moved_functions.h"
#include "tools/coverage/unchanged_lines.h"

namespace bedrock {

// Runs git with the arguments, which leave out its name, and gives its status
// and standard output.
using Git = absl::FunctionRef<absl::StatusOr<ProgramRun>(
    const std::vector<std::string> &arguments)>;

// The commits of the head that the base does not have, as BASE..HEAD of git:
// the base may have gained others since the head left it.
struct GitRange {
  std::string base;
  std::string head;
  // The namespace of the project (unchanged_lines.h). Empty for none.
  std::string outer_namespace = {};
};

// The regular expression, for `git grep -E`, of a line that declares the
// namespace `name`, also within another or as the outer one.
std::string DeclarationOf(std::string_view name);

// The added lines of each file that the range changes, with those that change
// no behaviour. A namespace is retired when no file of the head declares it.
absl::StatusOr<absl::btree_map<std::string, AddedLines>> AddedLinesOfRange(
    const GitRange &commits, Git git);

// The changed lines of the range but those.
absl::StatusOr<ChangedLines> ChangedLinesOfRange(const GitRange &commits,
                                                 Git git);

// The functions of C and C++ files that the range only moves.
absl::StatusOr<std::vector<MovedFunction>> MovedFunctionsOfRange(
    const GitRange &commits, Git git);

// The text that the file `path` of the repository had before the range. Nothing
// if there was none.
absl::StatusOr<std::string> TextBefore(const GitRange &commits,
                                       const std::string &path, Git git);

// Runs the git of `path` (a list of directories as in PATH) in the repository
// at `workspace`, or in the current directory if that is empty.
absl::StatusOr<ProgramRun> RunGit(std::string_view workspace,
                                  std::string_view path,
                                  const std::vector<std::string> &arguments);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_COVERAGE_GIT_RANGE_H_
