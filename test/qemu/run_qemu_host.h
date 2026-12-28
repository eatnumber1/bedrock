// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_RUN_QEMU_HOST_H_
#define TEST_QEMU_RUN_QEMU_HOST_H_

// The machine that run_qemu runs on: its environment, the programs it is given
// and the files it writes.
#include <sys/types.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/fd.h"
#include "test/qemu/environment.h"

namespace dcfs {

// What a shell calls the status of a child: its exit status, or 128 and the
// signal that ended it.
int ShellStatus(int wait_status);

// Prints a line on the standard output, or the standard error, at once: the
// programs that run beside this one write there too.
void Say(std::string_view line);
void SayError(std::string_view line);

// A size of a disk in bytes: a number with an optional K, M or G.
absl::StatusOr<int64_t> ParseDiskSize(std::string_view text);

// Writes all of `text` at the position of `fd`.
absl::Status WriteAll(const FileDescriptor &fd, std::string_view text);

// Appends the file at `path` to the one at `to`, which is made if missing.
absl::Status AppendFile(std::string_view path, std::string_view to);
absl::Status AppendText(std::string_view text, std::string_view to);

class RunQemuHost {
 public:
  // From the environment this program was started with: DCFS_PRESSURE_PROBE and
  // DCFS_HOST_TOOLS, a file of the directory of the declared tools, which
  // becomes the PATH of every program that is run.
  static absl::StatusOr<RunQemuHost> Make(const Environment &environment);

  // The value of the variable `name`; empty if it is unset.
  std::string Get(std::string_view name) const;
  // What the programs run from now on have for `name`.
  void Set(std::string_view name, std::string_view value);
  std::vector<std::string> Variables() const;

  // The declared tool `name`, by its path.
  std::string Tool(std::string_view name) const;
  // The arguments that start the pressure probe (pressure_probe.cc).
  std::vector<std::string> Probe(std::vector<std::string> arguments) const;

  // Runs a program whose output is this one's own; returns its ShellStatus.
  absl::StatusOr<int> Run(const std::vector<std::string> &argv) const;
  // Runs a program and returns what it printed on its standard output, less
  // the newline at the end; an error if it fails. It reads `input`.
  absl::StatusOr<std::string> Ask(const std::vector<std::string> &argv,
                                  std::string_view input = {}) const;
  // As Ask of the pressure probe, for an answer that is one number.
  absl::StatusOr<int64_t> AskProbeNumber(
      std::vector<std::string> arguments) const;
  // As Ask of the pressure probe, for an answer that is a list of words.
  absl::StatusOr<std::vector<std::string>> AskProbeWords(
      std::vector<std::string> arguments) const;

 private:
  Environment environment_;
  std::string probe_;
  std::string tools_;
};

}  // namespace dcfs

#endif  // TEST_QEMU_RUN_QEMU_HOST_H_
