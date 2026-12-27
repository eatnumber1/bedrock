// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest/init_ram_disks.h"

#include <fcntl.h>
#include <sys/stat.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/guest/init_tools.h"

namespace dcfs {
namespace {

constexpr std::string_view kDirectory = "/ramdisks";
constexpr std::string_view kProgramsDirectory = "/opt/fstools/usr";
// From kProgramsDirectory, so that the paths are short.
constexpr std::string_view kLibraries = "lib/x86_64-linux-gnu";
constexpr std::string_view kMke2fsConfiguration = "../etc/mke2fs.conf";
constexpr mode_t kFileMode = 0644;
constexpr mode_t kNodeMode = 0600;

absl::Status MakeSparseFile(const std::string &path, int64_t bytes) {
  ASSIGN_OR_RETURN(
      FileDescriptor file,
      BackingOpenat(DirFd::kCwd, path, O_WRONLY | O_CREAT | O_EXCL, kFileMode));
  return BackingFtruncate(file, bytes);
}

absl::Status Succeeds(const InitTools &tools,
                      const std::vector<std::string> &argv,
                      std::string_view directory = {}) {
  int status = tools.Run(argv, {.directory = std::string(directory)});
  if (status == 0) return absl::OkStatus();
  return InternalErrorBuilder() << argv[0] << " exited with " << status;
}

// The next free loop device, over `file`: its name (loop0).
absl::StatusOr<std::string> Attach(const InitTools &tools,
                                   const std::string &file) {
  ToolOutput free = tools.Read({"losetup", "-f"});
  if (free.status != 0) {
    return InternalErrorBuilder() << "no loop device is free";
  }
  RETURN_IF_ERROR(Succeeds(tools, {"losetup", free.text, file}));
  std::string name(absl::StripPrefix(free.text, "/dev/"));
  // As a virtio disk says, so that what a file system decides from it (btrfs's
  // ssd mode, ext4's allocator) is what it decides on the host's disks.
  RETURN_IF_ERROR(WriteStringToFile(
      absl::StrCat("/sys/block/", name, "/queue/rotational"), "1\n"));
  return name;
}

absl::Status MakeRamDisk(const InitTools &tools, const RamDisk &disk,
                         std::string_view xfs_options) {
  std::string node = absl::StrCat("/dev/", disk.device);
  // Taken by another disk of the list, or by a virtio disk: under `bazel
  // coverage` run_qemu attaches the disk of the profiles, /dev/vda.
  if (BackingFstatat(DirFd::kCwd, node, AT_SYMLINK_NOFOLLOW).ok()) {
    return AlreadyExistsErrorBuilder()
           << node << " exists already (two disks of one name, or the coverage "
           << "disk, /dev/vda)";
  }
  std::string file = absl::StrCat(kDirectory, "/", disk.device, ".img");
  RETURN_IF_ERROR(MakeSparseFile(file, disk.bytes));
  // On the file, as run_qemu formats an image. On the loop device mke2fs would
  // see one that does not read as zeros after a discard, and leave the inode
  // tables to the kernel's ext4lazyinit thread: writes that no test asked for.
  ASSIGN_OR_RETURN(std::vector<std::string> mkfs,
                   MkfsCommand(disk.fstype, file, xfs_options));
  RETURN_IF_ERROR(Succeeds(tools, mkfs, kProgramsDirectory));
  ASSIGN_OR_RETURN(std::string loop, Attach(tools, file));
  ASSIGN_OR_RETURN(struct stat device,
                   BackingFstatat(DirFd::kCwd, absl::StrCat("/dev/", loop)));
  RETURN_IF_ERROR(
      BackingMknodat(DirFd::kCwd, node, S_IFBLK | kNodeMode, device.st_rdev));
  Say(absl::StrFormat("init: RAM disk %s: %s, %d bytes, /dev/%s over %s", node,
                      disk.fstype, disk.bytes, loop, file));
  return absl::OkStatus();
}

}  // namespace

absl::StatusOr<std::vector<RamDisk>> ParseRamDisks(std::string_view word) {
  constexpr size_t kFields = 3;
  std::vector<RamDisk> disks;
  for (std::string_view spec : absl::StrSplit(word, ',')) {
    std::vector<std::string> fields = absl::StrSplit(spec, ':');
    RamDisk disk;
    if (fields.size() != kFields ||
        !absl::SimpleAtoi(fields.back(), &disk.bytes)) {
      return InvalidArgumentErrorBuilder()
             << "'" << spec << "' is not a RAM disk (<device>:<fstype>:"
             << "<bytes>)";
    }
    disk.device = fields[0];
    disk.fstype = fields[1];
    disks.push_back(std::move(disk));
  }
  return disks;
}

absl::StatusOr<std::vector<std::string>> MkfsCommand(
    std::string_view fstype, const std::string &file,
    std::string_view xfs_options) {
  std::vector<std::string> command = {
      absl::StrCat(kLibraries, "/ld-linux-x86-64.so.2"), "--library-path",
      absl::StrCat(kLibraries, ":lib")};
  std::vector<std::string> mkfs;
  if (fstype == "ext4") {
    mkfs = {"sbin/mke2fs", "-q", "-F", "-t", "ext4"};
  } else if (fstype == "btrfs") {
    mkfs = {"sbin/mkfs.btrfs", "-q", "-f"};
  } else if (fstype == "xfs") {
    if (xfs_options.empty()) {
      return InvalidArgumentErrorBuilder()
             << "no dcfs_xfs_mkfs= word on the command line";
    }
    mkfs = {"sbin/mkfs.xfs", "-q", "-f"};
    for (std::string_view option :
         absl::StrSplit(xfs_options, ',', absl::SkipEmpty())) {
      mkfs.emplace_back(option);
    }
  } else {
    return InvalidArgumentErrorBuilder()
           << "unknown file system '" << fstype << "' for a RAM disk";
  }
  command.insert(command.end(), mkfs.begin(), mkfs.end());
  command.push_back(file);
  return command;
}

absl::Status MakeRamDisks(InitTools tools, const std::vector<RamDisk> &disks,
                          std::string_view xfs_options) {
  tools.Export("MKE2FS_CONFIG", kMke2fsConfiguration);
  int64_t total = 0;
  for (const RamDisk &disk : disks) total += disk.bytes;
  RETURN_IF_ERROR(MakeDirectories(kDirectory));
  RETURN_IF_ERROR(BackingMount("ramdisks", kDirectory, "tmpfs", 0,
                               absl::StrCat("size=", total).c_str()));
  for (const RamDisk &disk : disks) {
    RETURN_IF_ERROR(MakeRamDisk(tools, disk, xfs_options));
  }
  return absl::OkStatus();
}

}  // namespace dcfs
