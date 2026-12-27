// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/mountinfo.h"

#include <optional>
#include <string_view>

#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::AllOf;
using ::testing::Eq;
using ::testing::Field;
using ::testing::Optional;

// Any number of optional fields may stand before the "-".
TEST(ParseMountinfoLineTest, TakesALineApart) {
  for (std::string_view line :
       {"36 35 98:0 /a /mnt\\0402 rw,noatime - ext3 /dev/root rw,errors=x",
        "36 35 98:0 /a /mnt\\0402 rw,noatime shared:1 master:2 - ext3 "
        "/dev/root rw,errors=x"}) {
    EXPECT_THAT(
        ParseMountinfoLine(line),
        Optional(AllOf(
            Field(&MountinfoLine::mount_id, Eq("36")),
            Field(&MountinfoLine::device, Eq("98:0")),
            Field(&MountinfoLine::mount_point, Eq("/mnt\\0402")),
            Field(&MountinfoLine::mount_options, Eq("rw,noatime")),
            Field(&MountinfoLine::type, Eq("ext3")),
            Field(&MountinfoLine::source, Eq("/dev/root")),
            Field(&MountinfoLine::superblock_options, Eq("rw,errors=x")))))
        << line;
  }
}

TEST(ParseMountinfoLineTest, ASourceMayBeEmpty) {
  EXPECT_THAT(ParseMountinfoLine("36 35 0:5 / /mnt rw - tmpfs  rw,size=1k"),
              Optional(AllOf(Field(&MountinfoLine::source, Eq("")),
                             Field(&MountinfoLine::superblock_options,
                                   Eq("rw,size=1k")))));
}

TEST(ParseMountinfoLineTest, ALineThatLacksAFieldIsNone) {
  for (std::string_view line :
       {"", "36 35 98:0 /a /mnt", "36 35 98:0 /a /mnt rw",
        "36 35 98:0 /a /mnt rw shared:1 ext3 /dev/root rw",
        "36 35 98:0 /a - rw ext3 /dev/root rw",
        "36 35 98:0 /a /mnt rw - ext3 /dev/root"}) {
    EXPECT_THAT(ParseMountinfoLine(line), Eq(std::nullopt)) << line;
  }
}

}  // namespace
}  // namespace bedrock
