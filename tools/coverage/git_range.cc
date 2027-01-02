// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/coverage/git_range.h"

// WIFEXITED and WEXITSTATUS: misc-include-cleaner attributes the POSIX macros
// to this C header (docs/style.md, "A POSIX macro").
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros are defined here.
#include <stdlib.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "tools/coverage/diff_coverage.h"
#include "tools/coverage/moved_functions.h"
#include "tools/coverage/unchanged_lines.h"
#include "weakens/process_runner.h"

namespace bedrock {
namespace {

bool ExitedWith(int status, const ProgramRun &run) {
  return WIFEXITED(run.wait_status) && WEXITSTATUS(run.wait_status) == status;
}

// The range from where the head left the base. What the base gained since then
// is no change of the head: `git diff BASE HEAD` would give its old text as
// added.
absl::StatusOr<GitRange> SinceTheFork(GitRange range, Git git) {
  ASSIGN_OR_RETURN(ProgramRun run, git({"merge-base", range.base, range.head}));
  if (!ExitedWith(0, run)) {
    return InternalErrorBuilder()
           << "git merge-base failed: the base and the head need a common "
              "commit";
  }
  range.base = absl::StripAsciiWhitespace(run.output);
  return range;
}

// The diff of the range with `context` (`-U0`), of `paths`, or of all files.
// git says itself on standard error what is wrong.
absl::StatusOr<std::string> Diff(const GitRange &range, Git git,
                                 std::string_view context = "-U0",
                                 const std::vector<std::string> &paths = {}) {
  // The algorithm is named: a user's diff.algorithm must not change which lines
  // are judged.
  std::vector<std::string> command = {"-c",
                                      "core.quotepath=off",
                                      "diff",
                                      "--diff-algorithm=myers",
                                      std::string(context),
                                      "--no-color",
                                      "--no-ext-diff",
                                      range.base,
                                      range.head,
                                      "--"};
  command.insert(command.end(), paths.begin(), paths.end());
  ASSIGN_OR_RETURN(ProgramRun run, git(command));
  if (!ExitedWith(0, run)) {
    return InternalErrorBuilder() << "git diff failed";
  }
  return std::move(run.output);
}

// The output of `git grep`, which is empty where nothing matches: its status is
// 1 then.
absl::StatusOr<std::string> Grep(std::vector<std::string> arguments, Git git) {
  arguments.insert(arguments.begin(), "grep");
  ASSIGN_OR_RETURN(ProgramRun run, git(arguments));
  if (!ExitedWith(0, run) && !ExitedWith(1, run)) {
    return InternalErrorBuilder() << "git grep failed";
  }
  return std::move(run.output);
}

// The files of `revision` that hold a raw string, each with the line of its
// first one.
absl::StatusOr<absl::btree_map<std::string, int>> RawStringFiles(
    const std::string &revision, Git git) {
  ASSIGN_OR_RETURN(std::string found,
                   Grep({"-n", "-z", "-F", "-e", "R\"", revision, "--"}, git));
  absl::btree_map<std::string, int> files;
  std::string prefix = absl::StrCat(revision, ":");
  for (std::string_view match :
       absl::StrSplit(found, '\n', absl::SkipEmpty())) {
    // NAME, a NUL, the line's number, a NUL, the line. A match in a binary
    // file is a sentence with no number: no file has that name.
    std::vector<std::string_view> parts =
        absl::StrSplit(match, absl::MaxSplits('\0', 2));
    std::string_view name = absl::StripPrefix(parts[0], prefix);
    int line = 0;
    if (parts.size() == 1 || !absl::SimpleAtoi(parts[1], &line)) continue;
    // The matches of a file come in the order of its lines.
    files.emplace(name, line);
  }
  return files;
}

absl::StatusOr<absl::btree_map<std::string, AddedLines>> AddedLinesOfDiff(
    std::string_view diff, const GitRange &range, Git git) {
  RetiredNamespaces retired = {.outer = range.outer_namespace};
  for (std::string &name : RemovedNamespaces(diff, range.outer_namespace)) {
    ASSIGN_OR_RETURN(
        std::string found,
        Grep({"-l", "-E", DeclarationOf(name), range.head, "--"}, git));
    if (found.empty()) retired.names.push_back(std::move(name));
  }
  using RawStrings = absl::btree_map<std::string, int>;
  ASSIGN_OR_RETURN(RawStrings raw, RawStringFiles(range.head, git));
  ASSIGN_OR_RETURN(RawStrings before, RawStringFiles(range.base, git));
  for (const auto &[name, line] : before) {
    raw.emplace(name, kNoRawStringAtHead);
  }
  return AddedLinesOf(diff, retired, raw);
}

}  // namespace

std::string DeclarationOf(std::string_view name) {
  return absl::StrCat(
      "^[[:space:]]*(inline[[:space:]]+)?namespace[[:space:]]+"
      "([[:alnum:]_]+::)*",
      name, "([[:space:]]|[{]|::|$)");
}

absl::StatusOr<absl::btree_map<std::string, AddedLines>> AddedLinesOfRange(
    const GitRange &commits, Git git) {
  ASSIGN_OR_RETURN(GitRange range, SinceTheFork(commits, git));
  ASSIGN_OR_RETURN(std::string diff, Diff(range, git));
  return AddedLinesOfDiff(diff, range, git);
}

absl::StatusOr<ChangedLines> ChangedLinesOfRange(const GitRange &commits,
                                                 Git git) {
  ASSIGN_OR_RETURN(GitRange range, SinceTheFork(commits, git));
  ASSIGN_OR_RETURN(std::string diff, Diff(range, git));
  ASSIGN_OR_RETURN(ChangedLines changed, ParseChangedLines(diff));
  using FileLines = absl::btree_map<std::string, AddedLines>;
  ASSIGN_OR_RETURN(FileLines files, AddedLinesOfDiff(diff, range, git));
  for (auto &[file, lines] : changed) {
    const std::vector<int> &unchanged = files[file].unchanged;
    std::erase_if(lines, [&](const ChangedLine &line) {
      return absl::c_linear_search(unchanged, line.number);
    });
  }
  absl::erase_if(changed, [](const auto &file) { return file.second.empty(); });
  return changed;
}

absl::StatusOr<std::vector<MovedFunction>> MovedFunctionsOfRange(
    const GitRange &commits, Git git) {
  ASSIGN_OR_RETURN(GitRange range, SinceTheFork(commits, git));
  // The context is chosen: more lines than any file of ours has. Of a longer
  // one, the lines far from every change are not read.
  ASSIGN_OR_RETURN(std::string diff,
                   Diff(range, git, "-U1000000", {"*.c", "*.cc", "*.h"}));
  return MovedFunctionsOf(diff);
}

absl::StatusOr<std::string> TextBefore(const GitRange &commits,
                                       const std::string &path, Git git) {
  ASSIGN_OR_RETURN(GitRange range, SinceTheFork(commits, git));
  // `git show` fails alike for a file that is not there and for any other
  // reason.
  ASSIGN_OR_RETURN(ProgramRun listed,
                   git({"ls-tree", "--name-only", range.base, "--", path}));
  if (!ExitedWith(0, listed)) {
    return InternalErrorBuilder() << "git ls-tree failed";
  }
  if (listed.output.empty()) return "";
  ASSIGN_OR_RETURN(ProgramRun run,
                   git({"show", absl::StrCat(range.base, ":", path)}));
  if (!ExitedWith(0, run)) return InternalErrorBuilder() << "git show failed";
  return std::move(run.output);
}

absl::StatusOr<ProgramRun> RunGit(std::string_view workspace,
                                  std::string_view path,
                                  const std::vector<std::string> &arguments) {
  ASSIGN_OR_RETURN(std::string git, groundrules::ResolveProgram("git", path));
  std::vector<std::string> command = {"git"};
  command.insert(command.end(), arguments.begin(), arguments.end());
  return RunProgram(git, command, Capture::kStdout, {.directory = workspace});
}

}  // namespace bedrock
