// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_GUEST_INIT_SNAPSHOT_H_
#define TEST_QEMU_GUEST_INIT_SNAPSHOT_H_

// The guest's side of a snapshot (test/qemu/README.md, "Guests from a
// snapshot").

#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "test/qemu/guest/init_tools.h"
#include "test/qemu/snapshot_run.h"

namespace dcfs {

// Reads the SnapshotRun of the disk `device`. QEMU stops the guest in this read
// and saves it; each guest that resumes reads the disk of its own run.
absl::StatusOr<SnapshotRun> AwaitSnapshotRun(std::string_view device);

// Gives this guest what `run` and its disk `device` hold: the clocks, the
// randomness, the command line and the test's files. Takes the disk away then:
// a test sees the disks of a guest that booted.
absl::Status BecomeRun(const SnapshotRun &run, std::string_view device,
                       const InitTools &tools);

// Exports to the test what the kernel gives its first process as environment:
// the words NAME=VALUE of `command_line` that `booted`, the command line of the
// snapshot's boot, lacks. Takes back kSnapshotWord, which only `booted` has.
void ExportNewWords(std::string_view booted, std::string_view command_line,
                    InitTools &tools);

}  // namespace dcfs

#endif  // TEST_QEMU_GUEST_INIT_SNAPSHOT_H_
