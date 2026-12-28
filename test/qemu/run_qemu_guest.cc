// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/run_qemu_guest.h"

#include <fcntl.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

// NOLINTNEXTLINE(modernize-deprecated-headers): SIGKILL is of this header.
#include <signal.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <ctime>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "absl/strings/strip.h"
#include "absl/time/time.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/syscalls_extra.h"
#include "test/qemu/run_qemu_host.h"

namespace dcfs {
namespace {

// The time since some start, to measure with.
absl::StatusOr<absl::Duration> Uptime() {
  ASSIGN_OR_RETURN(struct timespec now,
                   // NOLINTNEXTLINE(misc-include-cleaner): <ctime> has it
                   syscalls::clock_gettime(CLOCK_MONOTONIC));
  return absl::DurationFromTimespec(now);
}

class Guest {
 public:
  Guest(const GuestCommand &command, FileDescriptor console)
      : command_(command), console_(std::move(console)) {}

  absl::Status Start(const FileDescriptor &console);
  absl::StatusOr<GuestEnd> AwaitEnd();

 private:
  // Whether QEMU has not been waited for, so that the pid is still its own.
  bool Unreaped() const { return child_.valid(); }
  absl::Status Kill() const { return syscalls::kill(pid_, SIGKILL); }
  absl::Status AwaitEvent();
  absl::StatusOr<absl::Duration> TimeLeft();
  absl::Status ReadConsole();
  absl::Status TakeLine(std::string_view line);
  absl::Status Reap();

  const GuestCommand &command_;
  FileDescriptor console_;
  FileDescriptor child_;  // a pidfd, until QEMU is waited for
  pid_t pid_ = 0;
  absl::Duration started_;
  std::string line_;  // the console's last line, which may go on
  GuestEnd end_;
};

absl::Status Guest::Start(const FileDescriptor &console) {
  std::vector<syscalls::SpawnAction> actions;
  // A guest that is to be cut reads nothing.
  if (command_.cut.has_value()) {
    actions.push_back(syscalls::SpawnAction::Open(STDIN_FILENO, "/dev/null",
                                                  O_RDONLY, /*mode=*/0));
  }
  int number = DescriptorNumbers(std::span(&console, 1)).front();
  for (int stream : {STDOUT_FILENO, STDERR_FILENO}) {
    actions.push_back(syscalls::SpawnAction::Dup2(number, stream));
  }
  ASSIGN_OR_RETURN(started_, Uptime());
  ASSIGN_OR_RETURN(
      pid_, syscalls::posix_spawn(command_.argv[0], actions, command_.argv,
                                  command_.variables));
  ASSIGN_OR_RETURN(child_, syscalls::pidfd_open(pid_));
  return absl::OkStatus();
}

// How long the guest may still run: for ever, but for one that is to be cut and
// has not printed its marker.
absl::StatusOr<absl::Duration> Guest::TimeLeft() {
  if (!command_.cut.has_value() || end_.timed_out || !Unreaped()) {
    return absl::InfiniteDuration();
  }
  ASSIGN_OR_RETURN(absl::Duration now, Uptime());
  return std::max(started_ + command_.cut->limit - now, absl::ZeroDuration());
}

absl::Status Guest::Reap() {
  int wait_status = 0;
  RETURN_IF_ERROR(syscalls::waitpid(pid_, &wait_status, 0).status());
  end_.status = ShellStatus(wait_status);
  return child_.Close();
}

absl::Status Guest::TakeLine(std::string_view line) {
  // The console ends a line with a carriage return too. The marker is a line of
  // its own, not the same words inside another.
  absl::ConsumeSuffix(&line, "\r");
  if (!command_.cut.has_value() || end_.marker_read ||
      line != command_.cut->marker) {
    return absl::OkStatus();
  }
  end_.marker_read = true;
  if (!Unreaped()) return absl::OkStatus();
  // The cut is only ours if QEMU still runs: one that has ended by itself is
  // not there to kill.
  ASSIGN_OR_RETURN(short ended, syscalls::poll(child_, POLLIN, 0));
  if (ended != 0) return absl::OkStatus();
  end_.cut = true;
  return Kill();
}

absl::Status Guest::ReadConsole() {
  // chosen: 4 KiB, one page on x86-64; the copy does not depend on it.
  constexpr size_t kReadBytes = 4096;
  std::string piece(kReadBytes, '\0');
  ASSIGN_OR_RETURN(size_t n, BackingRead(console_, piece.data(), piece.size()));
  if (n == 0) return console_.Close();
  piece.resize(n);
  absl::c_replace(piece, '\0', '?');
  absl::PrintF("%s", piece);
  if (std::fflush(stdout) != 0) {
    return InternalErrorBuilder() << "the guest's console cannot be printed";
  }
  RETURN_IF_ERROR(AppendText(piece, command_.log));
  line_ += piece;
  size_t begin = 0;
  for (size_t end = line_.find('\n'); end != std::string::npos;
       end = line_.find('\n', begin)) {
    RETURN_IF_ERROR(
        TakeLine(std::string_view(line_).substr(begin, end - begin)));
    begin = end + 1;
  }
  line_.erase(0, begin);
  return absl::OkStatus();
}

absl::Status Guest::AwaitEvent() {
  // The one that is closed is not polled.
  std::array<syscalls::PollEntry, 2> entries{
      {{.fd = console_, .events = POLLIN}, {.fd = child_, .events = POLLIN}}};
  auto &[console, child] = entries;
  ASSIGN_OR_RETURN(absl::Duration left, TimeLeft());
  // cannot signal: a guest that hangs. The test's limit bounds the wait.
  absl::StatusOr<int> ready = syscalls::poll(entries, left);
  if (!ready.ok()) return OkIfErrno(ready.status(), EINTR);
  if (*ready == 0) {
    end_.timed_out = true;
    return Kill();
  }
  if (console.revents != 0) RETURN_IF_ERROR(ReadConsole());
  if (child.revents != 0) RETURN_IF_ERROR(Reap());
  return absl::OkStatus();
}

absl::StatusOr<GuestEnd> Guest::AwaitEnd() {
  absl::Status failed = absl::OkStatus();
  while (failed.ok() && (console_.valid() || child_.valid())) {
    failed = AwaitEvent();
  }
  if (failed.ok()) return end_;
  if (Unreaped()) {
    LogIfFailed(Kill(), "the kill of a guest that cannot be watched");
    LogIfFailed(Reap(), "the end of a guest that cannot be watched");
  }
  return failed;
}

}  // namespace

absl::StatusOr<GuestEnd> RunGuest(const GuestCommand &command) {
  ASSIGN_OR_RETURN(auto console, syscalls::socketpair(AF_UNIX, SOCK_STREAM, 0));
  Guest guest(command, std::move(console.first));
  RETURN_IF_ERROR(guest.Start(console.second));
  RETURN_IF_ERROR(console.second.Close());
  return guest.AwaitEnd();
}

}  // namespace dcfs
