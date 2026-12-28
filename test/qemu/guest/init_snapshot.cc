// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest/init_snapshot.h"

#include <fcntl.h>
#include <linux/random.h>

#include <cstddef>
#include <cstdio>
#include <ctime>
#include <string>
#include <string_view>
#include <utility>

#include "absl/algorithm/container.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/ioctl_requests.h"  // IWYU pragma: keep (RNDRESEEDCRNG)
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/syscalls_extra.h"
#include "test/qemu/guest/init_tools.h"
#include "test/qemu/snapshot_run.h"

namespace dcfs {
namespace {

// The module parameter of third_party/linux/0011: the rate that the TSC has
// from now on. The guest's clocks go on from where they were.
constexpr std::string_view kResumedKhz =
    "/sys/module/tsc/parameters/resumed_khz";
constexpr std::string_view kClocks =
    "/sys/devices/system/clocksource/clocksource0/available_clocksource";
constexpr std::string_view kCommandLine = "/proc/cmdline";
constexpr std::string_view kCommandLineOfRun = "/run/cmdline";

// Every guest that resumes has the random number generator of the snapshot, and
// so the boot ID and the names of temporary files that the others have. The
// ioctl gives it a new key, from RDSEED too (drivers/char/random.c:
// extract_entropy, Linux v6.18), which QEMU answers with the host's random
// numbers.
absl::Status Reseed() {
  ASSIGN_OR_RETURN(FileDescriptor generator,
                   BackingOpenat(DirFd::kCwd, "/dev/random", O_RDONLY));
  return BackingIoctl<RNDRESEEDCRNG>(generator).status();
}

absl::Status UnpackFiles(const std::string &device, const InitTools &tools) {
  ASSIGN_OR_RETURN(FileDescriptor disk,
                   BackingOpenat(DirFd::kCwd, device, O_RDONLY));
  RETURN_IF_ERROR(
      BackingLseek(disk, kSnapshotArchiveOffset, SEEK_SET).status());
  if (tools.Run({"busybox", "cpio", "-i", "-d", "-u"},
                {.directory = "/", .input = &disk}) != 0) {
    return InternalErrorBuilder() << "the test's files could not be unpacked";
  }
  return absl::OkStatus();
}

// Takes the disk from its driver, as if the machine had none.
absl::Status RemoveDisk(std::string_view device) {
  std::string_view name = device.substr(device.rfind('/') + 1);
  ASSIGN_OR_RETURN(
      std::string bus_device,
      syscalls::readlink(absl::StrCat("/sys/block/", name, "/device")));
  return WriteStringToFile("/sys/bus/virtio/drivers/virtio_blk/unbind",
                           bus_device.substr(bus_device.rfind('/') + 1));
}

// A kernel that gave up the TSC as a clock refuses its rate when the guest
// resumes (third_party/linux/0011). It is seen here, before the guest is saved,
// so that no such snapshot is made.
absl::Status CheckTsc() {
  ASSIGN_OR_RETURN(std::string clocks, ReadFileToString(kClocks));
  if (absl::StrContains(clocks, "tsc")) return absl::OkStatus();
  return FailedPreconditionErrorBuilder()
         << "the guest's kernel gave up the machine's TSC, and has "
         << absl::StripAsciiWhitespace(clocks);
}

}  // namespace

absl::StatusOr<SnapshotRun> AwaitSnapshotRun(std::string_view device) {
  RETURN_IF_ERROR(CheckTsc());
  ASSIGN_OR_RETURN(FileDescriptor disk,
                   BackingOpenat(DirFd::kCwd, device, O_RDONLY | O_DIRECT));
  SnapshotRun run = {};
  ASSIGN_OR_RETURN(size_t bytes,
                   BackingPread(disk, &run, sizeof(run), kSnapshotRunOffset));
  if (bytes != sizeof(run)) {
    return DataLossErrorBuilder()
           << device << " has " << bytes << " bytes of the run";
  }
  if (!absl::c_linear_search(run.command_line, '\0')) {
    return DataLossErrorBuilder() << "the run's command line has no end";
  }
  return run;
}

absl::Status BecomeRun(const SnapshotRun &run, std::string_view device,
                       const InitTools &tools) {
  // First, since whatever runs reads the clocks.
  RETURN_IF_ERROR(WriteStringToFile(kResumedKhz, absl::StrCat(run.tsc_khz)));
  RETURN_IF_ERROR(ClockSettime(
      // NOLINTNEXTLINE(misc-include-cleaner): <ctime> has it
      CLOCK_REALTIME, {.tv_sec = run.seconds, .tv_nsec = run.nanoseconds}));
  RETURN_IF_ERROR(Reseed());
  RETURN_IF_ERROR(WriteStringToFile(
      kCommandLineOfRun, absl::StrCat(run.command_line.data(), "\n")));
  RETURN_IF_ERROR(BackingMount(std::string(kCommandLineOfRun).c_str(),
                               kCommandLine, nullptr, MS_BIND, nullptr));
  RETURN_IF_ERROR(UnpackFiles(std::string(device), tools));
  return RemoveDisk(device);
}

void ExportNewWords(std::string_view booted, std::string_view command_line,
                    InitTools &tools) {
  auto words = [](std::string_view line) {
    return absl::StrSplit(line, absl::ByAnyChar(" \n"), absl::SkipEmpty());
  };
  absl::flat_hash_set<std::string_view> old = words(booted);
  for (std::string_view word : words(command_line)) {
    if (old.contains(word)) continue;
    std::pair<std::string_view, std::string_view> variable =
        absl::StrSplit(word, absl::MaxSplits('=', 1));
    // A name with a dot is a module's parameter, not the first process's.
    if (!absl::StrContains(word, '=') ||
        absl::StrContains(variable.first, '.')) {
      continue;
    }
    tools.Export(variable.first, variable.second);
  }
  tools.Remove(kSnapshotWord);
}

}  // namespace dcfs
