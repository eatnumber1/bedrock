// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// How a tool that runs git starts it: a CommandRunner, so that its unit tests
// script the processes. ProcessRunner (process_runner.h) is the one that forks.
#ifndef GROUNDRULES_WEAKENS_COMMAND_RUNNER_H_
#define GROUNDRULES_WEAKENS_COMMAND_RUNNER_H_

#include <cstddef>
#include <span>
#include <string>

#include "absl/status/statusor.h"

namespace groundrules {

struct CommandResult {
  int exit_code = 0;
  // Standard output and standard error together; of git see ProcessRunner.
  std::string output = {};
};

// Runs `argv` (a program found on PATH, then its arguments) to the end. A
// non-zero exit code is a result; an error Status means the program could not
// be run.
class CommandRunner {
 public:
  // Copyable and movable: the fakes of the unit tests are values.
  CommandRunner() = default;
  CommandRunner(const CommandRunner &) = default;
  CommandRunner &operator=(const CommandRunner &) = default;
  CommandRunner(CommandRunner &&) = default;
  CommandRunner &operator=(CommandRunner &&) = default;
  // Out of line, in command_runner.cc, so that the vtable is emitted once.
  virtual ~CommandRunner();
  virtual absl::StatusOr<CommandResult> Run(
      std::span<const std::string> argv) = 0;
};

// git's exit code for a fatal error, such as `git show` of a path that is not
// in the revision: measured on git 2.43.0.
inline constexpr int kGitFatal = 128;
// The width of the commit ids a report prints: chosen, 12 hex digits.
inline constexpr std::size_t kShortIdLength = 12;

}  // namespace groundrules

namespace dcfs {
// They moved out of dcfs, whose tools still use them by its name.
// NOLINTNEXTLINE(google-build-using-namespace): see above.
using namespace groundrules;
}  // namespace dcfs

#endif  // GROUNDRULES_WEAKENS_COMMAND_RUNNER_H_
