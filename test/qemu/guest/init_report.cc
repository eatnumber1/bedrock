// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest/init_report.h"

// SIGTERM: misc-include-cleaner attributes it to this C header.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macro is defined here.
#include <signal.h>
#include <sys/socket.h>
#include <sys/types.h>

#include <cerrno>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/guest/cut_arm.h"
#include "test/qemu/guest/init_tools.h"
#include "test/qemu/guest/kernel_log.h"

namespace dcfs {
namespace {

std::vector<std::string> Words(std::string_view text) {
  return absl::StrSplit(text, absl::ByAsciiWhitespace(), absl::SkipEmpty());
}

std::vector<std::string> Joined(std::vector<std::string> argv,
                                const std::vector<std::string> &more) {
  argv.insert(argv.end(), more.begin(), more.end());
  return argv;
}

}  // namespace

MemorySampler::MemorySampler(pid_t pid, FileDescriptor announced,
                             std::string out)
    : pid_(pid), announced_(std::move(announced)), out_(std::move(out)) {}

absl::StatusOr<MemorySampler> MemorySampler::Start(
    const InitTools &tools, std::string_view out, bool slow,
    const std::vector<std::string> &args) {
  // One that an earlier sampler left would pass for this one's.
  RETURN_IF_ERROR(OkIfErrno(BackingUnlinkat(DirFd::kCwd, out, 0), ENOENT));
  ASSIGN_OR_RETURN((auto [reader, writer]),
                   syscalls::socketpair(AF_UNIX, SOCK_STREAM, 0));
  std::vector<std::string> argv = {"mem_sampler", "--announce"};
  if (slow) argv.emplace_back("--slow");
  argv.emplace_back(out);
  ASSIGN_OR_RETURN(pid_t pid,
                   tools.Start(Joined(std::move(argv), args), writer));
  return MemorySampler(pid, std::move(reader), std::string(out));
}

std::string MemorySampler::LastLine() const {
  char announced = 0;
  // An error or the end of the pipe: the sampler has gone, and the file has
  // what it left.
  LogIfFailed(BackingRead(announced_, &announced, 1),
              "whether the memory sampler has a line");
  absl::StatusOr<std::string> line = ReadFileToString(out_);
  Stop();
  if (!line.ok()) {
    LogIfFailed(line, "the memory line");
    return "";
  }
  return std::string(absl::StripTrailingAsciiWhitespace(*line));
}

void MemorySampler::Stop() const {
  LogIfFailed(syscalls::kill(pid_, SIGTERM), "the end of the memory sampler");
  LogIfFailed(syscalls::waitpid(pid_, nullptr, 0),
              "the wait for the end of the memory sampler");
}

std::string ReclaimBase(const InitTools &tools) {
  ToolOutput counters = tools.Read({"testutil", "reclaim-counters"});
  return counters.status == 0 ? counters.text : "0 0";
}

std::vector<std::string> MemoryLines(const InitTools &tools,
                                     std::string_view memory_line,
                                     std::string_view base) {
  if (memory_line.empty()) return {};
  ToolOutput report =
      tools.Read(Joined({"testutil", "reclaim-report"}, Words(base)));
  if (report.status == 0) {
    return {absl::StrCat(memory_line, " ", report.text)};
  }
  return {std::string(memory_line),
          report.text.empty()
              ? "KERNEL-OOPS: testutil reclaim-report gave no line"
              : report.text};
}

std::string ScanKernelLog(const InitTools &tools) {
  int status = tools.Run({"kernel_oops"});
  if (status == 0) return "";
  return absl::StrCat("KERNEL-OOPS: kernel_oops status ", status);
}

void SayKernelFailures(const InitTools &tools) {
  absl::StatusOr<std::string> log = KernelLog();
  if (log.ok()) {
    for (const std::string &line : OutOfMemoryLines(*log)) Say(line);
  } else {
    LogIfFailed(log, "the kernel's lines about memory it ran out of");
  }
  if (std::string failed = ScanKernelLog(tools); !failed.empty()) Say(failed);
}

void DumpProfiles(const InitTools &tools,
                  const std::vector<std::string> &programs,
                  const std::string &directory, const std::string &disk) {
  // A daemon the test left running writes its profile only when it exits:
  // SIGTERM is its normal shutdown, and a second one, for a daemon already
  // stopping, is harmless, since the profile is continuous. The profile is
  // written before a process is gone, so the tar has complete files.
  std::vector<std::string> names = Joined(programs, {"testutil"});
  std::string pids = tools.Read(Joined({"pidof"}, names)).text;
  Say(absl::StrCat("init: waiting for the exit of: ",
                   pids.empty() ? "nothing" : pids));
  std::vector<std::string> running = Words(pids);
  for (const std::string &word : running) {
    pid_t pid = 0;
    // One that has ended since has written its profile.
    if (absl::SimpleAtoi(word, &pid)) {
      LogIfFailed(OkIfErrno(syscalls::kill(pid, SIGTERM), ESRCH),
                  "the end of a process with a profile");
    }
  }
  if (!running.empty()) {
    // One that fails says so; the tar then has the profiles that there are.
    static_cast<void>(
        tools.Run(Joined({"flight_recorder", "waitexit"}, running)));
  }
  for (std::string_view line :
       absl::StrSplit(tools.Read({"ls", "-l", directory}).text, '\n')) {
    Say(absl::StrCat("init: cov ", line));
  }
  if (tools.Run({"tar", "-c", "-C", directory, "."}, {.output = disk}) == 0) {
    Say(absl::StrCat("init: profiles written to ", disk));
  } else {
    Say(absl::StrCat("init: could not write the profiles to ", disk));
  }
  syscalls::sync();
}

void AwaitNode(const InitTools &tools, const std::string &path) {
  // testutil says what it could not wait for; the mount of the node then fails.
  static_cast<void>(tools.Run({"testutil", "waitpath", path}));
}

void Finish(const InitTools &tools) {
  // A recorder that fails changes no verdict.
  static_cast<void>(tools.Run({"flight_recorder", "stop"}));
  // The verdict just printed may still be in the tty layer or the emulated UART
  // when the reboot ends the machine at once: `drain` returns when the console
  // has sent it all.
  static_cast<void>(tools.Run({"flight_recorder", "drain"}));
  std::string reboot = "reboot";
  if (std::optional<std::string> own = tools.Get("DCFS_REBOOT");
      own.has_value()) {
    reboot = *std::move(own);
  }
  static_cast<void>(tools.Run({reboot, "-f"}));
}

}  // namespace dcfs
