// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/run_qemu_host.h"

#include <fcntl.h>
// WIFSIGNALED and the like: misc-include-cleaner attributes them to this
// header.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros are defined here.
#include <stdlib.h>
#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "test/qemu/environment.h"

namespace dcfs {
namespace {

// chosen: rw-r--r--, as a file that a person reads.
constexpr mode_t kFileMode = 0644;

absl::StatusOr<FileDescriptor> OpenToAppend(std::string_view path) {
  return BackingOpenat(DirFd::kCwd, path, O_WRONLY | O_CREAT | O_APPEND,
                       kFileMode);
}

// How many bytes the letter `unit` at the end of a size stands for; 1 if it is
// no unit.
int64_t BytesOfUnit(char unit) {
  constexpr int64_t kKibi = 1024;
  switch (unit) {
    case 'K':
      return kKibi;
    case 'M':
      return kKibi * kKibi;
    case 'G':
      return kKibi * kKibi * kKibi;
    default:
      return 1;
  }
}

}  // namespace

int ShellStatus(int wait_status) {
  constexpr int kSignalled = 128;
  if (WIFSIGNALED(wait_status)) return kSignalled + WTERMSIG(wait_status);
  return WEXITSTATUS(wait_status);
}

void Say(std::string_view line) {
  absl::PrintF("%s\n", line);
  if (std::fflush(stdout) != 0) SayError("a line could not be printed");
}

void SayError(std::string_view line) {
  absl::FPrintF(stderr, "run-qemu.sh: %s\n", line);
}

absl::StatusOr<int64_t> ParseDiskSize(std::string_view text) {
  int64_t unit = text.empty() ? 1 : BytesOfUnit(text.back());
  std::string_view digits = text;
  if (unit > 1) digits.remove_suffix(1);
  int64_t number = 0;
  if (!absl::c_all_of(digits, absl::ascii_isdigit) ||
      !absl::SimpleAtoi(digits, &number) || number == 0 ||
      number > std::numeric_limits<int64_t>::max() / unit) {
    return InvalidArgumentErrorBuilder()
           << '"' << text
           << "\" is not a size (a number with an optional K, M or G)";
  }
  return number * unit;
}

absl::Status WriteAll(const FileDescriptor &fd, std::string_view text) {
  while (!text.empty()) {
    ASSIGN_OR_RETURN(size_t n, BackingWrite(fd, text.data(), text.size()));
    text.remove_prefix(n);
  }
  return absl::OkStatus();
}

absl::Status AppendFile(std::string_view path, std::string_view to) {
  // chosen: 1 MiB, few calls for an image of a GiB; the copy does not depend
  // on it.
  constexpr size_t kChunkBytes = size_t{1} << 20;
  ASSIGN_OR_RETURN(FileDescriptor from,
                   BackingOpenat(DirFd::kCwd, path, O_RDONLY));
  ASSIGN_OR_RETURN(FileDescriptor out, OpenToAppend(to));
  std::string buffer(kChunkBytes, '\0');
  while (true) {
    ASSIGN_OR_RETURN(size_t n, BackingRead(from, buffer.data(), buffer.size()));
    if (n == 0) return absl::OkStatus();
    RETURN_IF_ERROR(WriteAll(out, std::string_view(buffer).substr(0, n)));
  }
}

absl::Status AppendText(std::string_view text, std::string_view to) {
  ASSIGN_OR_RETURN(FileDescriptor out, OpenToAppend(to));
  return WriteAll(out, text);
}

absl::StatusOr<RunQemuHost> RunQemuHost::Make(const Environment &environment) {
  RunQemuHost host;
  host.environment_ = environment;
  host.probe_ = host.Get("DCFS_PRESSURE_PROBE");
  std::string marker = host.Get("DCFS_HOST_TOOLS");
  if (host.probe_.empty()) {
    return InvalidArgumentErrorBuilder() << "DCFS_PRESSURE_PROBE: must be set";
  }
  if (marker.empty()) {
    return InvalidArgumentErrorBuilder() << "DCFS_HOST_TOOLS: must be set";
  }
  if (!absl::StartsWith(marker, "/")) {
    ASSIGN_OR_RETURN(std::string here, syscalls::getcwd());
    marker = absl::StrCat(here, "/", marker);
  }
  host.tools_ = marker.substr(0, marker.rfind('/'));
  host.Set("PATH", host.tools_);
  return host;
}

std::string RunQemuHost::Get(std::string_view name) const {
  std::optional<std::string> value = environment_.Get(name);
  if (!value.has_value()) return "";
  return *std::move(value);
}

void RunQemuHost::Set(std::string_view name, std::string_view value) {
  environment_ = environment_.With(name, value);
}

std::vector<std::string> RunQemuHost::Variables() const {
  std::vector<std::string> variables;
  for (const auto &[name, value] : environment_.Entries()) {
    variables.push_back(absl::StrCat(name, "=", value));
  }
  return variables;
}

std::string RunQemuHost::Tool(std::string_view name) const {
  return absl::StrCat(tools_, "/", name);
}

std::vector<std::string> RunQemuHost::Probe(
    std::vector<std::string> arguments) const {
  arguments.insert(arguments.begin(), probe_);
  return arguments;
}

absl::StatusOr<int> RunQemuHost::Run(
    const std::vector<std::string> &argv) const {
  std::vector<std::pair<std::string, std::string>> variables =
      environment_.Entries();
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(argv[0], argv, Capture::kNothing,
                                              {.environment = variables,
                                               .replace_environment = true}));
  return ShellStatus(run.wait_status);
}

absl::StatusOr<std::string> RunQemuHost::Ask(
    const std::vector<std::string> &argv, std::string_view input) const {
  std::vector<std::pair<std::string, std::string>> variables =
      environment_.Entries();
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(argv[0], argv, Capture::kStdout,
                                              {.environment = variables,
                                               .replace_environment = true,
                                               .input = input}));
  if (run.wait_status != 0) {
    return FailedPreconditionErrorBuilder()
           << argv[0] << (argv.size() > 1 ? absl::StrCat(" ", argv[1]) : "")
           << " failed with status " << ShellStatus(run.wait_status);
  }
  if (absl::EndsWith(run.output, "\n")) run.output.pop_back();
  return std::move(run.output);
}

absl::StatusOr<int64_t> RunQemuHost::AskProbeNumber(
    std::vector<std::string> arguments) const {
  ASSIGN_OR_RETURN(std::string answer, Ask(Probe(std::move(arguments))));
  int64_t number = 0;
  if (!absl::SimpleAtoi(answer, &number)) {
    return InternalErrorBuilder()
           << probe_ << " answered '" << answer << "', which is no number";
  }
  return number;
}

absl::StatusOr<std::vector<std::string>> RunQemuHost::AskProbeWords(
    std::vector<std::string> arguments) const {
  ASSIGN_OR_RETURN(std::string answer, Ask(Probe(std::move(arguments))));
  return absl::StrSplit(answer, absl::ByAnyChar(" \n"), absl::SkipEmpty());
}

}  // namespace dcfs
