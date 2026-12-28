// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_SNAPSHOT_RUN_H_
#define TEST_QEMU_SNAPSHOT_RUN_H_

// The disk that run_qemu gives a guest that resumes from a snapshot (README.md,
// "Guests from a snapshot"): what the run has of its own, a SnapshotRun, and
// after it the archive of the test's files (cpio, not compressed).

#include <sys/types.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace dcfs {

// The word of the kernel's command line that names the disk, in the boot that
// the snapshot is of. A guest that resumed has the command line of its own run,
// which lacks it.
inline constexpr std::string_view kSnapshotWord = "dcfs_snapshot";

// One block, which the guest reads with O_DIRECT, so that no page of an earlier
// read can stand for it. The guest's init waits for this read when the snapshot
// is taken.
//
// chosen: 4096, a multiple of each logical block size that QEMU gives a disk.
inline constexpr size_t kSnapshotRunBytes = 4096;
// chosen: 2048, x86's COMMAND_LINE_SIZE: no guest has a longer command line.
inline constexpr size_t kSnapshotCommandLineBytes = 2048;

struct alignas(kSnapshotRunBytes) SnapshotRun {
  // The rate of this machine's TSC, which is the guest's under TCG.
  uint32_t tsc_khz;
  // CLOCK_REALTIME of the host when it made the disk.
  int64_t seconds;
  int64_t nanoseconds;
  // The command line that a boot of this run would have, with a NUL.
  std::array<char, kSnapshotCommandLineBytes> command_line;
};
static_assert(sizeof(SnapshotRun) == kSnapshotRunBytes);

// Away from the start of the disk, where the kernel looks for partitions while
// it boots.
//
// chosen: 1 MiB, more than any partition table that it knows takes.
inline constexpr off_t kSnapshotRunOffset = off_t{1} << 20;
inline constexpr off_t kSnapshotArchiveOffset =
    kSnapshotRunOffset + off_t{kSnapshotRunBytes};
// Every run's disk has the size of the one that the snapshot was taken with,
// which the guest's kernel has read by then. The file is sparse.
//
// chosen: 256 MiB, more than the guest's memory, where the files go.
inline constexpr off_t kSnapshotDiskBytes = off_t{256} << 20;

}  // namespace dcfs

#endif  // TEST_QEMU_SNAPSHOT_RUN_H_
