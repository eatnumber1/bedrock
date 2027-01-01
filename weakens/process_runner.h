// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef GROUNDRULES_WEAKENS_PROCESS_RUNNER_H_
#define GROUNDRULES_WEAKENS_PROCESS_RUNNER_H_

#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/statusor.h"
#include "weakens/command_runner.h"

namespace groundrules {

// The path of the program `name`: itself when it has a '/', else the first
// executable regular file of that name in a directory of `path` (an empty
// component is the current directory; a directory that does not exist is
// skipped).
absl::StatusOr<std::string> ResolveProgram(std::string_view name,
                                           std::string_view path);

// Runs the programs of the test-first check as child processes: argv[0] is
// searched for in `path` (a ':'-separated list, as PATH) unless it has a '/',
// and the child's standard output and error come back together. Of git the
// error comes back, after the output, only if it is fatal, and is logged
// otherwise: it may be a warning, which is no answer. A child that
// dies of a signal has exit code 128 plus the signal, as a shell reports it.
// The child starts in `directory`, or in the caller's if that is empty.
class ProcessRunner : public CommandRunner {
 public:
  explicit ProcessRunner(std::string path, std::string directory = {})
      : path_(std::move(path)), directory_(std::move(directory)) {}

  absl::StatusOr<CommandResult> Run(std::span<const std::string> argv) override;

 private:
  std::string path_;
  std::string directory_;
};

}  // namespace groundrules

namespace dcfs {
// They moved out of dcfs, whose tools still use them by its name.
// NOLINTNEXTLINE(google-build-using-namespace): see above.
using namespace groundrules;
}  // namespace dcfs

#endif  // GROUNDRULES_WEAKENS_PROCESS_RUNNER_H_
