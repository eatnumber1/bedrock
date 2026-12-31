// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof: tried crux-llvm, which cannot take mountinfo of any length or a
// callback that looks a device node up.
#include "test/qemu/guest/flush_devices.h"

#include <string>
#include <string_view>

#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace dcfs {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

// A guest's mountinfo: the initramfs root, a plain disk, a device-mapper
// device (the flakey table of a fault test), the same disk mounted a second
// time, a loop device, and mounts that sit on no block device.
constexpr std::string_view kMountinfo =
    "1 1 0:1 / / rw - rootfs rootfs rw\n"
    "20 1 254:0 / /mnt/fault rw,relatime shared:3 - ext4 /dev/mapper/flakey "
    "rw\n"
    "21 1 253:16 / /mnt/src rw,relatime - ext4 /dev/vdb rw\n"
    "22 1 253:16 /sub /mnt/again rw,relatime - ext4 /dev/vdb rw\n"
    "23 1 7:0 / /mnt/loop rw - xfs /dev/loop0 rw\n"
    "24 1 0:30 / /proc rw - proc proc rw\n"
    "25 1 0:40 / /mnt/dcfs rw - fuse.dcfs dcfs rw,user_id=0\n";

// The source nodes of kMountinfo and of the btrfs lines below. A source that
// is not one of those cannot be stat'ed, so the decision is mountinfo's, as
// it was before the drop looked the node up.
FlushMountDevice NodeOfMount(std::string_view source,
                             std::string_view mountinfo_device) {
  if (source == "/dev/mapper/flakey" || source == "/dev/mapper/fbacking") {
    return FlushMountDevice{.major_minor = "254:0", .is_device_mapper = true};
  }
  if (source == "/dev/vdb") {
    return FlushMountDevice{.major_minor = "253:16", .is_device_mapper = false};
  }
  if (source == "/dev/loop0") {
    return FlushMountDevice{.major_minor = "7:0", .is_device_mapper = false};
  }
  return FlushMountDevice{
      .major_minor = std::string(mountinfo_device),
      .is_device_mapper = mountinfo_device.starts_with("254:")};
}

TEST(DevicesToFlushTest, ABlockDeviceThatHoldsAMountedFilesystemIsFlushedOnce) {
  EXPECT_THAT(DevicesToFlush(kMountinfo, NodeOfMount),
              ElementsAre("/dev/vdb", "/dev/loop0"));
}

// btrfs reports an anonymous 0:N in mountinfo, not the disk's major:minor.
// Two subvolume mounts of one filesystem can have different 0:N on one disk.
constexpr std::string_view kBtrfsMountinfo =
    "20 1 0:30 / /mnt/fault rw - btrfs /dev/mapper/fbacking rw\n"
    "21 1 0:31 /sub /mnt/again rw - btrfs /dev/mapper/fbacking rw\n"
    "22 1 0:40 / /mnt/plain rw - btrfs /dev/vdb rw\n"
    "23 1 0:41 /sub /mnt/plain2 rw - btrfs /dev/vdb rw\n";

TEST(DevicesToFlushTest, ABtrfsOnADeviceMapperDeviceIsLeftAlone) {
  EXPECT_THAT(DevicesToFlush(kBtrfsMountinfo, NodeOfMount),
              ElementsAre("/dev/vdb"));
}

class NoDeviceToFlushTest
    : public testing::TestWithParam<bedrock::NamedInput<std::string_view>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(NoDeviceToFlushTest, IsFlushed) {
  EXPECT_THAT(DevicesToFlush(GetParam().input, NodeOfMount), IsEmpty());
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, NoDeviceToFlushTest,
    testing::Values(
        bedrock::NamedInput<std::string_view>{
            "ADeviceMapperDeviceIsLeftAlone",
            "20 1 254:0 / /mnt rw - ext4 /dev/mapper/flakey rw\n"},
        bedrock::NamedInput<std::string_view>{
            "AMountOnNoDeviceNodeIsLeftAlone",
            "24 1 0:30 / /proc rw - proc proc rw\n"},
        bedrock::NamedInput<std::string_view>{
            "AMalformedLineIsSkipped",
            "21 1 253:16 / /mnt rw ext4 /dev/vdb rw\n"
            "21 1\n"
            "21 1 253:16 / /mnt rw - ext4\n"}),
    bedrock::CaseName());

TEST(KernelIsSmpTest, AnSmpKernelsVersionHasTheSmpWord) {
  EXPECT_TRUE(
      KernelIsSmp("#1 SMP PREEMPT_DYNAMIC Tue Dec 22 00:00:00 UTC 2026\n"));
  EXPECT_TRUE(KernelIsSmp("#1 SMP Tue Dec 22 00:00:00 UTC 2026\n"));
}

class KernelIsNotSmpTest
    : public testing::TestWithParam<bedrock::NamedInput<std::string_view>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(KernelIsNotSmpTest, HasNoSmpWord) {
  EXPECT_FALSE(KernelIsSmp(GetParam().input));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, KernelIsNotSmpTest,
    testing::Values(
        bedrock::NamedInput<std::string_view>{
            "AKernelWithoutSmp", "#1 Tue Dec 22 00:00:00 UTC 2026\n"},
        bedrock::NamedInput<std::string_view>{
            "APreemptibleKernelWithoutSmp",
            "#1 PREEMPT Tue Dec 22 00:00:00 UTC 2026\n"},
        bedrock::NamedInput<std::string_view>{
            "OnlyTheWholeWordCounts", "#1 SMPX NOSMP Tue Dec 22 2026\n"},
        bedrock::NamedInput<std::string_view>{"AnEmptyVersion", ""},
        bedrock::NamedInput<std::string_view>{"AnEmptyLine", "\n"}),
    bedrock::CaseName());

}  // namespace
}  // namespace dcfs
