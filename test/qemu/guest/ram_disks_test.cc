// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// qemu_test's ram_disks, from inside the guest: the test's disks are in its
// memory, not files of the host, with the size and the file system that the
// target declares (vdb, ext4, 64M; vdc, xfs, 320M), and what a file system or
// the device mapper does on them is what it does on a virtio disk.
#include <fcntl.h>
#include <linux/magic.h>
#include <sys/statfs.h>
#include <sys/sysmacros.h>
#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/dm_device.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/guest/aligned_buffer.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;

constexpr std::string_view kMount = "/mnt/ram";
constexpr uint64_t kSectorBytes = 512;
constexpr uint64_t kMebibyte = uint64_t{1} << 20;
constexpr uint64_t kExt4Bytes = 64 * kMebibyte;
constexpr uint64_t kXfsBytes = 320 * kMebibyte;

// The directory of `disk` (vdb) in sysfs, which has it under the name of its
// loop device.
absl::StatusOr<std::string> Sysfs(std::string_view disk) {
  ASSIGN_OR_RETURN(struct stat node,
                   BackingFstatat(DirFd::kCwd, absl::StrCat("/dev/", disk)));
  return absl::StrCat("/sys/dev/block/", major(node.st_rdev), ":",
                      minor(node.st_rdev));
}

// The byte at `offset` of `disk`.
absl::StatusOr<uint8_t> ByteAt(std::string_view disk, off_t offset) {
  ASSIGN_OR_RETURN(FileDescriptor device,
                   BackingOpenat(DirFd::kCwd, absl::StrCat("/dev/", disk),
                                 O_RDONLY | O_CLOEXEC));
  uint8_t byte = 0;
  ASSIGN_OR_RETURN(size_t got, BackingPread(device, &byte, 1, offset));
  if (got != 1) return InternalErrorBuilder() << disk << " ends at " << offset;
  return byte;
}

struct DeclaredDisk {
  std::string name;
  uint64_t bytes = 0;
};

std::vector<DeclaredDisk> DeclaredDisks() {
  return {{.name = "vdb", .bytes = kExt4Bytes},
          {.name = "vdc", .bytes = kXfsBytes}};
}

TEST(RamDiskTest, IsAFileOfTheTmpfsOfTheRamDisks) {
  for (const DeclaredDisk &disk : DeclaredDisks()) {
    SCOPED_TRACE(disk.name);
    std::string file = absl::StrCat("/ramdisks/", disk.name, ".img");
    ASSERT_OK_AND_ASSIGN(std::string sysfs, Sysfs(disk.name));
    EXPECT_THAT(ReadFileToString(absl::StrCat(sysfs, "/loop/backing_file")),
                IsOkAndHolds(absl::StrCat(file, "\n")));
    ASSERT_OK_AND_ASSIGN(struct statfs where, syscalls::statfs(file));
    EXPECT_EQ(where.f_type, TMPFS_MAGIC);
    // The guest's root is a tmpfs too, of another size.
    EXPECT_EQ(where.f_blocks * static_cast<uint64_t>(where.f_bsize),
              kExt4Bytes + kXfsBytes);
  }
}

TEST(RamDiskTest, HasTheDeclaredSize) {
  for (const DeclaredDisk &disk : DeclaredDisks()) {
    SCOPED_TRACE(disk.name);
    ASSERT_OK_AND_ASSIGN(std::string sysfs, Sysfs(disk.name));
    EXPECT_THAT(ReadFileToString(absl::StrCat(sysfs, "/size")),
                IsOkAndHolds(absl::StrCat(disk.bytes / kSectorBytes, "\n")));
  }
}

// As a virtio disk says; btrfs and ext4 choose by it.
TEST(RamDiskTest, SaysThatItIsRotational) {
  for (const DeclaredDisk &disk : DeclaredDisks()) {
    SCOPED_TRACE(disk.name);
    ASSERT_OK_AND_ASSIGN(std::string sysfs, Sysfs(disk.name));
    EXPECT_THAT(ReadFileToString(absl::StrCat(sysfs, "/queue/rotational")),
                IsOkAndHolds("1\n"));
  }
}

TEST(RamDiskTest, IsNoVirtioDisk) {
  for (const DeclaredDisk &disk : DeclaredDisks()) {
    EXPECT_THAT(
        BackingFstatat(DirFd::kCwd, absl::StrCat("/sys/block/", disk.name)),
        StatusIs(absl::StatusCode::kNotFound));
  }
}

// Made on the file, as the host makes an image, the inode tables are marked
// zeroed; made on the block device they are left to the kernel's ext4lazyinit
// thread, whose writes no test asked for. bg_flags is at 0x12 of a group
// descriptor, and group 0's is in block 1 (fs/ext4/ext4.h:struct
// ext4_group_desc, fs/ext4/ext4.h:EXT4_BG_INODE_ZEROED, Linux v6.18).
TEST(RamDiskExt4Test, TheInodeTablesAreZeroed) {
  constexpr off_t kFlags = 4096 + 0x12;
  constexpr unsigned kInodeTableZeroed = 4;
  ASSERT_OK_AND_ASSIGN(uint8_t flags, ByteAt("vdb", kFlags));
  EXPECT_EQ(flags & kInodeTableZeroed, kInodeTableZeroed) << int{flags};
}

// 4096-byte blocks are the checked-in mke2fs.conf's: mke2fs alone gives a file
// system of 64 MiB blocks of 1024. s_log_block_size is at 0x18 of the
// superblock, which starts at byte 1024 (fs/ext4/ext4.h:struct
// ext4_super_block, Linux v6.18).
TEST(RamDiskExt4Test, Mke2fsHadTheProfile) {
  constexpr off_t kLogBlockSize = 1024 + 0x18;
  constexpr int kLogOf4096 = 2;  // 1024 << 2
  EXPECT_THAT(ByteAt("vdb", kLogBlockSize), IsOkAndHolds(kLogOf4096));
}

// The low byte of sb_features_incompat, a big endian word at 216
// (guest/xfs_features_test.cc).
TEST(RamDiskXfsTest, HasExchangeRangeAndParentPointers) {
  constexpr off_t kFeaturesIncompatLowByte = 219;
  constexpr unsigned kFeatures = (1U << 6) | (1U << 7);
  ASSERT_OK_AND_ASSIGN(uint8_t features,
                       ByteAt("vdc", kFeaturesIncompatLowByte));
  EXPECT_EQ(features & kFeatures, kFeatures) << int{features};
}

// The file systems on the disks, and what is counted of them.
class MountedRamDiskTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_THAT(syscalls::mkdir(kMount, kMode), IsOk()); }
  void TearDown() override {
    EXPECT_THAT(BackingUnlinkat(DirFd::kCwd, kMount, AT_REMOVEDIR), IsOk());
  }

  static absl::Status Mount(const std::string &device,
                            const std::string &fstype) {
    return BackingMount(device.c_str(), kMount, fstype.c_str(), 0, nullptr);
  }
  static absl::Status Unmount() { return BackingUmount2(kMount, 0); }

  static constexpr mode_t kMode = 0755;
};

// The sectors that the cost report counts as written: the fourth of the reads,
// the writes, the sectors read and written, and the flushes.
absl::StatusOr<uint64_t> CountedSectorsWritten() {
  constexpr size_t kSectorsWritten = 3;
  std::vector<std::string> argv = {"cost_report", "counts",
                                   "/sys/fs/cgroup/dcfs", "", ""};
  ASSIGN_OR_RETURN(ProgramRun run,
                   RunProgram("/bin/cost_report", argv, Capture::kStdout));
  std::vector<std::string> counts = absl::StrSplit(run.output, ' ');
  uint64_t sectors = 0;
  if (counts.size() <= kSectorsWritten ||
      !absl::SimpleAtoi(counts[kSectorsWritten], &sectors)) {
    return InternalErrorBuilder() << "no counts of the disks: " << run.output;
  }
  return sectors;
}

// The bytes that the io controller counts as written to vdc by the cgroup of
// the test's cost, which this program is in (cost_exec): 0 before the first.
absl::StatusOr<uint64_t> BytesWrittenByTheCgroup() {
  ASSIGN_OR_RETURN(struct stat node, BackingFstatat(DirFd::kCwd, "/dev/vdc"));
  std::string device =
      absl::StrCat(major(node.st_rdev), ":", minor(node.st_rdev), " ");
  ASSIGN_OR_RETURN(std::string io_stat,
                   ReadFileToString("/sys/fs/cgroup/dcfs/io.stat"));
  for (std::string_view line : absl::StrSplit(io_stat, '\n')) {
    if (!absl::ConsumePrefix(&line, device)) continue;
    for (std::string_view field : absl::StrSplit(line, ' ')) {
      uint64_t bytes = 0;
      if (absl::ConsumePrefix(&field, "wbytes=") &&
          absl::SimpleAtoi(field, &bytes)) {
        return bytes;
      }
    }
  }
  return 0;
}

TEST_F(MountedRamDiskTest, AWriteIsCounted) {
  ASSERT_THAT(Mount("/dev/vdc", "xfs"), IsOk());
  // The mount writes too, and more than this test does.
  syscalls::sync();
  ASSERT_OK_AND_ASSIGN(uint64_t before, CountedSectorsWritten());
  ASSERT_OK_AND_ASSIGN(uint64_t cgroup_before, BytesWrittenByTheCgroup());
  {
    AlignedBuffer data = MakeAlignedBuffer(kMebibyte);
    constexpr mode_t kFileMode = 0644;
    ASSERT_OK_AND_ASSIGN(
        FileDescriptor file,
        BackingOpenat(DirFd::kCwd, absl::StrCat(kMount, "/file"),
                      O_WRONLY | O_CREAT | O_DIRECT | O_CLOEXEC, kFileMode));
    ASSERT_THAT(BackingPwrite(file, data.get(), kMebibyte, 0),
                IsOkAndHolds(kMebibyte));
  }
  ASSERT_OK_AND_ASSIGN(uint64_t after, CountedSectorsWritten());
  EXPECT_GE(after - before, kMebibyte / kSectorBytes);
  ASSERT_OK_AND_ASSIGN(uint64_t cgroup_after, BytesWrittenByTheCgroup());
  EXPECT_GE(cgroup_after - cgroup_before, kMebibyte);
  ASSERT_THAT(Unmount(), IsOk());
}

// A dm-flakey table that drops writes loses what was written after the switch,
// and keeps what was synced before.
TEST_F(MountedRamDiskTest, TheDeviceMapperDropsWritesOnIt) {
  constexpr uint64_t kSectors = kExt4Bytes / kSectorBytes;
  ASSERT_OK_AND_ASSIGN(
      DmDevice device,
      DmDevice::Create("ramdisk", kSectors, "linear", "/dev/vdb 0"));
  ASSERT_THAT(Mount(device.path(), "ext4"), IsOk());
  std::string kept = absl::StrCat(kMount, "/kept");
  std::string lost = absl::StrCat(kMount, "/lost");
  ASSERT_THAT(WriteStringToFile(kept, "kept"), IsOk());
  syscalls::sync();
  ASSERT_THAT(device.Switch("flakey", "/dev/vdb 0 0 1 1 drop_writes"), IsOk());
  ASSERT_THAT(WriteStringToFile(lost, "lost"), IsOk());
  syscalls::sync();
  ASSERT_THAT(Unmount(), IsOk());
  ASSERT_THAT(device.Switch("linear", "/dev/vdb 0"), IsOk());

  ASSERT_THAT(Mount(device.path(), "ext4"), IsOk());
  EXPECT_THAT(ReadFileToString(kept), IsOkAndHolds("kept"));
  EXPECT_THAT(ReadFileToString(lost), StatusIs(absl::StatusCode::kNotFound));
  ASSERT_THAT(Unmount(), IsOk());
  EXPECT_THAT(device.Remove(), IsOk());
}

}  // namespace
}  // namespace dcfs
