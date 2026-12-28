// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_GUEST_INIT_TOOLS_H_
#define TEST_QEMU_GUEST_INIT_TOOLS_H_

#include <sys/types.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/fd.h"
#include "test/qemu/environment.h"

namespace dcfs {

// Prints `line` on the console, before anything a program started later prints.
void Say(std::string_view line);

// The value of the word `name`=VALUE of the kernel's command line, the last one
// if there are several; empty when there is none.
std::string KernelWord(std::string_view cmdline, std::string_view name);

// Makes the directory `path` and those above it that are missing.
absl::Status MakeDirectories(std::string_view path);

// Where a program starts, what it reads and where its output goes.
struct ToolSetting {
  std::string output = {};     // a file, made or emptied; empty: the console
  std::string directory = {};  // empty: this process's
  // Its standard input, from where the file stands; null: this process's.
  const FileDescriptor *absl_nullable input = nullptr;
};

struct ToolOutput {
  int status = 0;    // as Run returns it
  std::string text;  // the standard output, less the newlines it ends in
};

// How guest/init (guest/init_main.cc) runs programs: with the environment it
// has built up, and with the exit status a shell has for them.
class InitTools {
 public:
  // A program named without a slash is the file of that name in `bin`.
  InitTools(std::string bin, Environment environment);

  // Sets a variable of every program started from now on.
  void Export(std::string_view name, std::string_view value);
  // As Export, unless the variable has a value already.
  void ExportDefault(std::string_view name, std::string_view value);
  // Takes a variable from every program started from now on.
  void Remove(std::string_view name);
  std::optional<std::string> Get(std::string_view name) const;

  // Runs `argv` and waits for its end: its exit status, 128 and the number of
  // the signal that ended it, or 127 when it could not be started; the last
  // two with a line on the console. As pid 1, reaps meanwhile whatever else
  // ends: a process whose parent has gone is a child of pid 1.
  int Run(const std::vector<std::string> &argv,
          const ToolSetting &setting = {}) const;

  // Runs `argv` and collects its standard output.
  ToolOutput Read(const std::vector<std::string> &argv) const;

  // Starts `argv`, its standard output the pipe or file `output`.
  absl::StatusOr<pid_t> Start(const std::vector<std::string> &argv,
                              const FileDescriptor &output) const;

  // Becomes `argv`. Returns only when that failed.
  absl::Status Become(const std::vector<std::string> &argv) const;

 private:
  std::string PathOf(std::string_view program) const;
  std::vector<std::string> Assignments() const;

  std::string bin_;
  Environment environment_;
};

}  // namespace dcfs

#endif  // TEST_QEMU_GUEST_INIT_TOOLS_H_
