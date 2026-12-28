// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/run_qemu_snapshot.h"

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/syscalls_extra.h"
#include "test/qemu/gzip_unpacked_size.h"
#include "test/qemu/run_qemu_host.h"
#include "test/qemu/snapshot_run.h"

namespace dcfs {
namespace {

// The driver of the one disk that these guests have.
constexpr std::string_view kDisk = "virtio-blk-device,drive=snapshot-run";
// The number that QEMU's monitor has in the command (Boot::QemuArguments).
constexpr int kMonitorDescriptor = 3;

// QEMU while it saves its guest: the process, and its monitor's protocol
// (qmp-spec.rst in QEMU 10.0's documentation): a line of JSON for each command,
// answer and event.
class SavingQemu {
 public:
  explicit SavingQemu(const SavingCommand &command) : command_(command) {}

  absl::Status Start();
  absl::Status Save();
  // Waits for its end, an error unless it ended well.
  absl::Status Reap() const;
  // SIGTERM, which timeout(1) passes on to QEMU.
  void Stop() const {
    LogIfFailed(syscalls::kill(pid_, SIGTERM), "the stop of a guest");
  }

 private:
  absl::Status Send(std::string_view json) {
    return WriteAll(monitor_, absl::StrCat(json, "\n"));
  }
  absl::StatusOr<std::string> ReadLine();
  // Reads until a line that has `text`, which is what `event` is told by.
  absl::Status Await(std::string_view text, std::string_view event);

  const SavingCommand &command_;
  FileDescriptor monitor_;
  std::string unread_;
  pid_t pid_ = 0;
};

absl::Status SavingQemu::Start() {
  ASSIGN_OR_RETURN(auto monitor, syscalls::socketpair(AF_UNIX, SOCK_STREAM, 0));
  constexpr mode_t kLogMode = 0644;
  const FileDescriptor &qemus = monitor.second;
  std::vector<syscalls::SpawnAction> actions = {
      syscalls::SpawnAction::Open(STDIN_FILENO, "/dev/null", O_RDONLY,
                                  /*mode=*/0),
      syscalls::SpawnAction::Open(STDOUT_FILENO, command_.log,
                                  O_WRONLY | O_CREAT | O_APPEND, kLogMode),
      syscalls::SpawnAction::Dup2(STDOUT_FILENO, STDERR_FILENO),
      syscalls::SpawnAction::Dup2(
          DescriptorNumbers(std::span(&qemus, 1)).front(), kMonitorDescriptor)};
  ASSIGN_OR_RETURN(
      pid_, syscalls::posix_spawn(command_.argv[0], actions, command_.argv,
                                  command_.variables));
  monitor_ = std::move(monitor.first);
  return absl::OkStatus();
}

absl::StatusOr<std::string> SavingQemu::ReadLine() {
  size_t end = unread_.find('\n');
  while (end == std::string::npos) {
    // chosen: 4 KiB, more than an event has; the loop does not depend on it.
    constexpr size_t kReadBytes = 4096;
    std::string piece(kReadBytes, '\0');
    ASSIGN_OR_RETURN(size_t bytes,
                     BackingRead(monitor_, piece.data(), piece.size()));
    if (bytes == 0) {
      return FailedPreconditionErrorBuilder() << "QEMU has ended";
    }
    unread_.append(piece, 0, bytes);
    end = unread_.find('\n');
  }
  std::string line = unread_.substr(0, end);
  unread_.erase(0, end + 1);
  return line;
}

absl::Status SavingQemu::Await(std::string_view text, std::string_view event) {
  while (true) {
    absl::StatusOr<std::string> line = ReadLine();
    if (!line.ok()) {
      return absl::StatusBuilder(line.status())
             << "while waiting for " << event;
    }
    if (absl::StrContains(*line, text)) return absl::OkStatus();
    if (absl::StrContains(*line, R"("error": )") ||
        absl::StrContains(*line, R"("status": "failed")")) {
      return InternalErrorBuilder()
             << "QEMU said " << *line << " instead of " << event;
    }
  }
}

absl::Status SavingQemu::Save() {
  RETURN_IF_ERROR(Await(R"("QMP")", "its greeting"));
  RETURN_IF_ERROR(Send(R"({"execute": "qmp_capabilities"})"));
  RETURN_IF_ERROR(
      Send(R"({"execute": "migrate-set-capabilities", "arguments": )"
           R"({"capabilities": [{"capability": "events", "state": true}]}})"));
  // Without a limit of its rate.
  RETURN_IF_ERROR(Send(R"({"execute": "migrate-set-parameters", "arguments": )"
                       R"({"max-bandwidth": 0}})"));
  // The guest starts only now (-S), so none of its events is lost.
  RETURN_IF_ERROR(Send(R"({"execute": "cont"})"));
  // The refused read of the SnapshotRun; then the guest stands.
  RETURN_IF_ERROR(Await(R"("BLOCK_IO_ERROR")", "the guest's read"));
  RETURN_IF_ERROR(Await(R"("STOP")", "the guest's stop"));
  RETURN_IF_ERROR(
      Send(absl::StrCat(R"({"execute": "migrate", "arguments": {"uri": "file:)",
                        command_.snapshot, R"("}})")));
  RETURN_IF_ERROR(Await(R"("status": "completed")", "the snapshot"));
  return Send(R"({"execute": "quit"})");
}

absl::Status SavingQemu::Reap() const {
  int wait_status = 0;
  RETURN_IF_ERROR(syscalls::waitpid(pid_, &wait_status, 0).status());
  if (wait_status == 0) return absl::OkStatus();
  return InternalErrorBuilder()
         << "QEMU ended with status " << ShellStatus(wait_status);
}

}  // namespace

std::string SnapshotWord() { return absl::StrCat(kSnapshotWord, "=/dev/vda"); }

// blkdebug fails each read of the sector of the SnapshotRun, and
// rerror=stop makes QEMU stop the guest at such a read instead of telling it.
// The request is part of what is saved: QEMU makes it again when the guest
// resumes, of the disk that the guest then has.
std::vector<std::string> SavingArguments() {
  constexpr int kSector = 512;
  return {"-S",
          // The guest is saved as one that stands. Without this, the one that
          // resumes would stand too, until its monitor is told to go on.
          "-global", "migration.store-global-state=off", "-blockdev",
          absl::StrCat(
              R"({"driver": "blkdebug", "node-name": "snapshot-run", )",
              R"("image": {"driver": "null-co", "read-zeroes": true, "size": )",
              kSnapshotDiskBytes, "}, ",
              R"("inject-error": [{"event": "none", "iotype": "read", )",
              R"("errno": 5, "once": false, "sector": )",
              kSnapshotRunOffset / kSector, "}]}"),
          "-device", absl::StrCat(kDisk, ",rerror=stop")};
}

std::vector<std::string> ResumingArguments(std::string_view snapshot,
                                           std::string_view run_disk) {
  return {"-incoming",
          absl::StrCat("file:", snapshot),
          "-drive",
          absl::StrCat("id=snapshot-run,file=", run_disk,
                       ",format=raw,if=none,cache=unsafe"),
          "-device",
          std::string(kDisk)};
}

absl::Status WriteRunDisk(const std::string &path,
                          std::string_view command_line, uint32_t tsc_khz,
                          const std::string &archive) {
  SnapshotRun run = {};
  run.tsc_khz = tsc_khz;
  if (command_line.size() >= run.command_line.size()) {
    return InvalidArgumentErrorBuilder()
           << "a command line of " << command_line.size() << " bytes";
  }
  std::ranges::copy(command_line, run.command_line.begin());
  ASSIGN_OR_RETURN(std::string packed, ReadFileToString(archive));
  ASSIGN_OR_RETURN(std::string files, MarginGunzip(packed));
  if (kSnapshotArchiveOffset + static_cast<off_t>(files.size()) >
      kSnapshotDiskBytes) {
    return ResourceExhaustedErrorBuilder()
           << "the test's files have " << files.size()
           << " bytes, more than the disk of a run has room for";
  }
  constexpr mode_t kMode = 0644;
  ASSIGN_OR_RETURN(
      FileDescriptor disk,
      BackingOpenat(DirFd::kCwd, path, O_WRONLY | O_CREAT | O_TRUNC, kMode));
  RETURN_IF_ERROR(BackingFtruncate(disk, kSnapshotDiskBytes));
  RETURN_IF_ERROR(
      BackingLseek(disk, kSnapshotArchiveOffset, SEEK_SET).status());
  RETURN_IF_ERROR(WriteAll(disk, files));
  // Last, since the guest's clock starts with it.
  ASSIGN_OR_RETURN(struct timespec now,
                   // NOLINTNEXTLINE(misc-include-cleaner): <ctime> has it
                   syscalls::clock_gettime(CLOCK_REALTIME));
  run.seconds = now.tv_sec;
  run.nanoseconds = now.tv_nsec;
  RETURN_IF_ERROR(BackingLseek(disk, kSnapshotRunOffset, SEEK_SET).status());
  std::string bytes(sizeof(run), '\0');
  Store(std::span<char>(bytes), run);
  return WriteAll(disk, bytes);
}

absl::StatusOr<bool> IsEmptyArchive(const std::string &path) {
  ASSIGN_OR_RETURN(std::string packed, ReadFileToString(path));
  ASSIGN_OR_RETURN(std::string files, MarginGunzip(packed));
  // The name of the first entry is after its header; this one ends an archive
  // (Linux's Documentation/driver-api/early-userspace/buffer-format.rst).
  constexpr size_t kHeaderBytes = 110;
  constexpr std::string_view kLastName = "TRAILER!!!";
  return files.size() > kHeaderBytes &&
         absl::StartsWith(std::string_view(files).substr(kHeaderBytes),
                          kLastName);
}

absl::Status SaveSnapshot(const SavingCommand &command) {
  SavingQemu qemu(command);
  RETURN_IF_ERROR(qemu.Start());
  absl::Status saved = qemu.Save();
  if (saved.ok()) return qemu.Reap();
  qemu.Stop();
  LogIfFailed(qemu.Reap(), "the end of a guest that could not be saved");
  return saved;
}

}  // namespace dcfs
