// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_RUN_QEMU_SNAPSHOT_H_
#define TEST_QEMU_RUN_QEMU_SNAPSHOT_H_

// A guest that is saved once and resumed by many runs (README.md, "Guests from
// a snapshot"): the QEMU arguments of the two sides, the disk of a run, and the
// saving itself.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"

namespace dcfs {

// The word of the kernel's command line for the boot that is saved.
std::string SnapshotWord();

// The arguments of QEMU for the guest that is saved, whose disk stops it at the
// SnapshotRun, and for one that resumes from the file `snapshot` with the disk
// `run_disk`. The rest of the command has to be the same.
std::vector<std::string> SavingArguments();
std::vector<std::string> ResumingArguments(std::string_view snapshot,
                                           std::string_view run_disk);

// Writes the disk of a run with the command line `command_line` and the files
// of `archive`, a compressed cpio archive.
absl::Status WriteRunDisk(const std::string &path,
                          std::string_view command_line, uint32_t tsc_khz,
                          const std::string &archive);

// Whether the compressed cpio archive at `path` holds no file.
absl::StatusOr<bool> IsEmptyArchive(const std::string &path);

struct SavingCommand {
  std::vector<std::string> argv;       // QEMU, its QMP monitor on descriptor 3
  std::vector<std::string> variables;  // the whole environment, NAME=value
  std::string log;                     // the file that the console goes to
  std::string snapshot;                // the file to write
};

// Runs QEMU until its guest waits for a SnapshotRun, saves it and ends it. An
// error has the reason; the console has what the guest said.
absl::Status SaveSnapshot(const SavingCommand &command);

}  // namespace dcfs

#endif  // TEST_QEMU_RUN_QEMU_SNAPSHOT_H_
