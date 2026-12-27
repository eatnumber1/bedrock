// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_GUEST_INIT_RAM_DISKS_H_
#define TEST_QEMU_GUEST_INIT_RAM_DISKS_H_

// The RAM disks of a guest (step 26.17): block devices whose blocks are sparse
// files in a tmpfs. The kernel's own RAM disk driver, brd, is not in the guest
// kernel, so each is a loop device over its file; the test declares the `loop`
// module.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "test/qemu/guest/init_tools.h"

namespace dcfs {

struct RamDisk {
  std::string device;  // vdb
  std::string fstype;
  int64_t bytes = 0;
};

// The disks of `word`, the value of dcfs_ramdisks= on the kernel's command
// line: <device>:<fstype>:<bytes>, separated by commas (run_qemu --ram-disks).
absl::StatusOr<std::vector<RamDisk>> ParseRamDisks(std::string_view word);

// The command that makes the file system `fstype` on `file`, with the programs
// that run_qemu put at /opt/fstools (fstools_archive.h), which run from
// /opt/fstools/usr through their own loader. `xfs_options` is the value of
// dcfs_xfs_mkfs=, separated by commas (xfs_mkfs_options.bzl).
absl::StatusOr<std::vector<std::string>> MkfsCommand(
    std::string_view fstype, const std::string &file,
    std::string_view xfs_options);

// Makes each disk: a file in the tmpfs /ramdisks, which holds no more than all
// the disks together, formatted, with a loop device over it and the node
// /dev/<device> for that, so that a test names its disks as it does virtio
// ones. Stops at the first failure.
absl::Status MakeRamDisks(InitTools tools, const std::vector<RamDisk> &disks,
                          std::string_view xfs_options);

}  // namespace dcfs

#endif  // TEST_QEMU_GUEST_INIT_RAM_DISKS_H_
