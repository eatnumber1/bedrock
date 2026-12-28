// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest/init_tools.h"

#include <fcntl.h>
// WIFEXITED and its like: include-cleaner attributes them to this C header.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros are defined here.
#include <stdlib.h>
#include <sys/types.h>
#include <unistd.h>

#include <cstddef>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/syscalls_extra.h"
#include "test/qemu/environment.h"

namespace dcfs {
namespace {

// What a shell's status is for a program it could not run, and what it adds to
// the number of the signal that ended one (POSIX sh, "Exit Status for
// Commands").
constexpr int kNotRunnable = 127;
constexpr int kSignalStatus = 128;

// The modes of the directories and files init makes.
constexpr mode_t kDirectoryMode = 0755;
constexpr mode_t kFileMode = 0644;

int ShellStatus(std::string_view program, int wait_status) {
  if (WIFEXITED(wait_status)) return WEXITSTATUS(wait_status);
  int signal = WTERMSIG(wait_status);
  Say(absl::StrFormat("init: %s was ended by signal %d", program, signal));
  return kSignalStatus + signal;
}

int CouldNotRun(std::string_view program, const absl::Status &why) {
  Say(absl::StrFormat("init: cannot run %s: %v", program, why));
  return kNotRunnable;
}

}  // namespace

void Say(std::string_view line) {
  absl::PrintF("%s\n", line);
  // A console that takes nothing has no other place to say so.
  static_cast<void>(std::fflush(stdout));
}

std::string KernelWord(std::string_view cmdline, std::string_view name) {
  std::string_view value;
  for (std::string_view word :
       absl::StrSplit(cmdline, absl::ByAnyChar(" \n"))) {
    if (absl::ConsumePrefix(&word, name) && absl::ConsumePrefix(&word, "=")) {
      value = word;
    }
  }
  return std::string(value);
}

absl::Status MakeDirectories(std::string_view path) {
  for (size_t end = path.find('/', 1);; end = path.find('/', end + 1)) {
    absl::Status made =
        BackingMkdirat(DirFd::kCwd, path.substr(0, end), kDirectoryMode);
    if (!made.ok() && !absl::IsAlreadyExists(made)) return made;
    if (end == std::string_view::npos) return absl::OkStatus();
  }
}

InitTools::InitTools(std::string bin, Environment environment)
    : bin_(std::move(bin)), environment_(std::move(environment)) {}

void InitTools::Export(std::string_view name, std::string_view value) {
  environment_ = environment_.With(name, value);
}

void InitTools::ExportDefault(std::string_view name, std::string_view value) {
  std::optional<std::string> present = Get(name);
  if (!present.has_value() || present->empty()) Export(name, value);
}

void InitTools::Remove(std::string_view name) {
  environment_ = environment_.Without(name);
}

std::optional<std::string> InitTools::Get(std::string_view name) const {
  return environment_.Get(name);
}

std::string InitTools::PathOf(std::string_view program) const {
  if (absl::StrContains(program, '/')) return std::string(program);
  return absl::StrCat(bin_, "/", program);
}

std::vector<std::string> InitTools::Assignments() const {
  std::vector<std::string> assignments;
  for (const auto &[name, value] : environment_.Entries()) {
    assignments.push_back(absl::StrCat(name, "=", value));
  }
  return assignments;
}

int InitTools::Run(const std::vector<std::string> &argv,
                   const ToolSetting &setting) const {
  std::vector<syscalls::SpawnAction> actions;
  if (!setting.directory.empty()) {
    actions.push_back(syscalls::SpawnAction::Chdir(setting.directory));
  }
  if (setting.input != nullptr) {
    const FileDescriptor &input = *setting.input;
    actions.push_back(syscalls::SpawnAction::Dup2(
        DescriptorNumbers(std::span(&input, 1)).front(), STDIN_FILENO));
  }
  if (!setting.output.empty()) {
    actions.push_back(syscalls::SpawnAction::Open(STDOUT_FILENO, setting.output,
                                                  O_WRONLY | O_CREAT | O_TRUNC,
                                                  kFileMode));
  }
  absl::StatusOr<pid_t> child =
      syscalls::posix_spawn(PathOf(argv[0]), actions, argv, Assignments());
  if (!child.ok()) return CouldNotRun(argv[0], child.status());
  pid_t awaited = syscalls::getpid() == 1 ? -1 : *child;
  while (true) {
    int wait_status = 0;
    absl::StatusOr<pid_t> ended = syscalls::waitpid(awaited, &wait_status, 0);
    if (!ended.ok()) return CouldNotRun(argv[0], ended.status());
    if (*ended == *child) return ShellStatus(argv[0], wait_status);
  }
}

ToolOutput InitTools::Read(const std::vector<std::string> &argv) const {
  absl::StatusOr<ProgramRun> run = RunProgram(
      PathOf(argv[0]), argv, Capture::kStdout,
      {.environment = environment_.Entries(), .replace_environment = true});
  if (!run.ok()) {
    return {.status = CouldNotRun(argv[0], run.status()), .text = ""};
  }
  std::string_view text = run->output;
  while (absl::ConsumeSuffix(&text, "\n")) {
  }
  return {.status = ShellStatus(argv[0], run->wait_status),
          .text = std::string(text)};
}

absl::StatusOr<pid_t> InitTools::Start(const std::vector<std::string> &argv,
                                       const FileDescriptor &output) const {
  std::vector<syscalls::SpawnAction> actions = {syscalls::SpawnAction::Dup2(
      DescriptorNumbers(std::span(&output, 1)).front(), STDOUT_FILENO)};
  return syscalls::posix_spawn(PathOf(argv[0]), actions, argv, Assignments());
}

absl::Status InitTools::Become(const std::vector<std::string> &argv) const {
  return syscalls::execve(PathOf(argv[0]), argv, Assignments());
}

}  // namespace dcfs
