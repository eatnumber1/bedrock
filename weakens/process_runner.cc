// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "weakens/process_runner.h"

#include <sys/stat.h>

// WIFSIGNALED, WTERMSIG and WEXITSTATUS: misc-include-cleaner attributes the
// POSIX macros to this C header that glibc defines them in.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros are defined here.
#include <stdlib.h>

#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/whole_file.h"
#include "weakens/command_runner.h"

namespace groundrules {
// The path of the program `name`: itself when it has a '/', else the first
// executable regular file of that name in a directory of `path`.
absl::StatusOr<std::string> ResolveProgram(std::string_view name,
                                           std::string_view path) {
  if (absl::StrContains(name, '/')) return std::string(name);
  for (std::string_view directory : absl::StrSplit(path, ':')) {
    std::string candidate =
        absl::StrCat(directory.empty() ? "." : directory, "/", name);
    absl::StatusOr<struct stat> found = bedrock::syscalls::stat(candidate);
    // The three execute bits of st_mode (S_IXUSR, S_IXGRP, S_IXOTH: inode(7)).
    constexpr int kAnyExecute = 0111;
    if (found.ok() && S_ISREG(found->st_mode) &&
        (found->st_mode & kAnyExecute) != 0) {
      return candidate;
    }
  }
  return bedrock::NotFoundErrorBuilder()
         << name << " is not in any directory of PATH (" << path << ")";
}

namespace {

int ExitCodeOf(int wait_status) {
  // As a shell reports it: 128 plus the signal for a death by signal (bash(1),
  // "Exit Status": 128+N for a fatal signal N).
  constexpr int kSignalStatusBase = 128;
  return WIFSIGNALED(wait_status) ? kSignalStatusBase + WTERMSIG(wait_status)
                                  : WEXITSTATUS(wait_status);
}

// git warns on its standard error of what is no error, such as a slow fetch.
// That must not be read as a part of its answer.
absl::StatusOr<CommandResult> RunGit(const std::string &program,
                                     std::span<const std::string> argv,
                                     std::string_view directory) {
  std::string name = "/tmp/git_errors.XXXXXX";
  absl::StatusOr<bedrock::FileDescriptor> errors =
      bedrock::syscalls::mkstemp(name);
  RETURN_IF_ERROR(errors.status());
  absl::StatusOr<bedrock::ProgramRun> run =
      bedrock::RunProgram(program, argv, bedrock::Capture::kStdout,
                          {.directory = directory, .error_output = &*errors});
  absl::StatusOr<std::string> said = bedrock::ReadFileToString(name);
  // Before any return, so that the file never stays.
  RETURN_IF_ERROR(bedrock::syscalls::unlink(name));
  RETURN_IF_ERROR(run.status());
  RETURN_IF_ERROR(said.status());
  CommandResult result = {.exit_code = ExitCodeOf(run->wait_status),
                          .output = std::move(run->output)};
  if (result.exit_code >= kGitFatal) {
    absl::StrAppend(&result.output, *said);
  } else if (!said->empty()) {
    LOG(WARNING) << absl::StrJoin(argv, " ") << " says: " << *said;
  }
  return result;
}

}  // namespace

absl::StatusOr<CommandResult> ProcessRunner::Run(
    std::span<const std::string> argv) {
  if (argv.empty()) {
    return bedrock::InvalidArgumentErrorBuilder() << "no program";
  }
  ASSIGN_OR_RETURN(std::string program, ResolveProgram(argv.front(), path_));
  if (program.ends_with("/git")) return RunGit(program, argv, directory_);
  ASSIGN_OR_RETURN(bedrock::ProgramRun run,
                   bedrock::RunProgram(program, argv, bedrock::Capture::kOutput,
                                       {.directory = directory_}));
  return CommandResult{.exit_code = ExitCodeOf(run.wait_status),
                       .output = std::move(run.output)};
}

}  // namespace groundrules
