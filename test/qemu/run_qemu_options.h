// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_RUN_QEMU_OPTIONS_H_
#define TEST_QEMU_RUN_QEMU_OPTIONS_H_

// The command line of run_qemu (run_qemu_main.cc has the usage).
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"

namespace dcfs {

struct RunQemuOptions {
  // Of the whole run, which may be of several boots.
  int boots = 1;
  std::vector<std::string> power_cuts;
  std::string expected_skips;

  // Of each boot.
  bool unit = false;
  std::string rootfs;
  std::string systemd_image;
  std::string qemu_img;
  std::string out_disk;
  std::string mem;
  std::string cpus;
  std::vector<std::string> archives;  // of --modules and --scripts, in order
  std::string ram_disks;
  std::string expect_kernel_failure;
  std::string kill_on;
  std::string keep_disks;
  std::string log_name;
  std::string flight_check;
  // A guest that is resumed, or saved to be (README.md, "Guests from a
  // snapshot"): the file of the saved guest, and the files of this test, which
  // the initramfs then lacks.
  std::string snapshot;
  std::string save_snapshot;
  std::string test_archive;
  std::string cmdline;  // the words of every --cmdline, joined by a space
  std::string cov_profdata;
  std::string cov_llvm_cov;
  std::string cov_collect;
  std::vector<std::string> cov_objects;
  std::string qemu;
  std::string qboot;
  std::string mke2fs;
  std::string mke2fs_conf;
  std::string mkfs_xfs;
  std::string mkfs_btrfs;
  std::string kernel;
  std::string initramfs;
  std::string guest_script;  // empty for --unit
  std::vector<std::string> disks;

  // Adds `words` to `cmdline`.
  void AddWords(std::string_view words);
};

// Reads the command line. The options of the whole run are found wherever they
// stand; the others come before the kernel.
absl::StatusOr<RunQemuOptions> ParseRunQemuOptions(
    std::span<const std::string> arguments);

// Why `options` cannot be booted: a tool that is missing or the host's own, or
// options that exclude each other.
absl::Status CheckRunQemuOptions(const RunQemuOptions &options);

// An error if `path` is under /usr, /bin or /sbin, the host's tools; `subject`
// names it, and `wanted` what it should be.
absl::Status RefuseHostPath(std::string_view subject, std::string_view path,
                            std::string_view wanted);

}  // namespace dcfs

#endif  // TEST_QEMU_RUN_QEMU_OPTIONS_H_
