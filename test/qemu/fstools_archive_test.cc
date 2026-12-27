// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/fstools_archive.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/cpio_newc.h"
#include "test/qemu/gzip_unpacked_size.h"
#include "test/qemu/small_elf.h"
#include "tools/script_test.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::FieldsAre;
using ::testing::HasSubstr;
using ::testing::Not;

constexpr std::string_view kLibraries = "usr/lib/x86_64-linux-gnu";

class FstoolsArchiveTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(root_, ScriptNewDirectory("tree"));
    std::vector<std::pair<std::string, std::string>> files = {
        {"usr/sbin/mke2fs", SmallElf({"libext2fs.so.2", "libc.so.6"})},
        {"usr/sbin/mkfs.xfs", SmallElf({"libc.so.6"})},
        {"usr/sbin/mkfs.btrfs", SmallElf({"libz.so.1", "libc.so.6"})},
        {"usr/sbin/e2fsck", "not wanted"},
        {InLibraries("ld-linux-x86-64.so.2"), "loader"},
        {InLibraries("libc.so.6"), SmallElf({})},
        {"usr/lib/libz.so.1", SmallElf({"libc.so.6"})},
        {InLibraries("libext2fs.so.2"), SmallElf({"libcom_err.so.2"})},
        {InLibraries("libcom_err.so.2"), SmallElf({})},
        {InLibraries("libunused.so.1"), SmallElf({})},
        {"mke2fs.conf", "[defaults]\n"}};
    for (const auto &[path, contents] : files) {
      ASSERT_THAT(ScriptWriteFile(InTree(path), contents), IsOk());
    }
  }

  static std::string InLibraries(std::string_view name) {
    return absl::StrCat(kLibraries, "/", name);
  }
  std::string InTree(std::string_view path) const {
    return absl::StrCat(root_, "/", path);
  }

  std::string root_;
};

TEST_F(FstoolsArchiveTest, HoldsTheToolsWhatTheyNeedAndTheProfile) {
  constexpr unsigned kDirectory = 040755;
  constexpr unsigned kExecutable = 0100755;
  constexpr unsigned kReadable = 0100644;
  std::string expected;
  auto directory = [&](std::string_view path) {
    CpioAddEntry(&expected, path, kDirectory, "");
  };
  auto program = [&](std::string_view path, std::string_view contents) {
    CpioAddEntry(&expected, absl::StrCat("opt/fstools/", path), kExecutable,
                 contents);
  };
  directory("opt");
  directory("opt/fstools");
  directory("opt/fstools/usr");
  directory("opt/fstools/usr/sbin");
  program("usr/sbin/mke2fs", SmallElf({"libext2fs.so.2", "libc.so.6"}));
  program("usr/sbin/mkfs.xfs", SmallElf({"libc.so.6"}));
  program("usr/sbin/mkfs.btrfs", SmallElf({"libz.so.1", "libc.so.6"}));
  directory("opt/fstools/usr/lib");
  directory("opt/fstools/usr/lib/x86_64-linux-gnu");
  program(InLibraries("libc.so.6"), SmallElf({}));
  program("usr/lib/libz.so.1", SmallElf({"libc.so.6"}));
  program(InLibraries("libext2fs.so.2"), SmallElf({"libcom_err.so.2"}));
  program(InLibraries("libcom_err.so.2"), SmallElf({}));
  program(InLibraries("ld-linux-x86-64.so.2"), "loader");
  directory("opt/fstools/etc");
  CpioAddEntry(&expected, "opt/fstools/etc/mke2fs.conf", kReadable,
               "[defaults]\n");
  CpioAddTrailer(&expected);

  ASSERT_OK_AND_ASSIGN(std::string archive,
                       FstoolsArchive(root_, InTree("mke2fs.conf")));
  // Not EXPECT_EQ, which would print both.
  EXPECT_TRUE(archive == expected);

  std::string out = InTree("out.cpio.gz");
  EXPECT_THAT(RunScript(ScriptPathFromEnv("MKFSTOOLS"),
                        {root_, InTree("mke2fs.conf"), out}),
              IsOkAndHolds(FieldsAre(0, "")));
  ASSERT_OK_AND_ASSIGN(std::string written, ScriptReadFile(out));
  ASSERT_OK_AND_ASSIGN(std::string unpacked, MarginGunzip(written));
  EXPECT_TRUE(unpacked == expected);
}

TEST_F(FstoolsArchiveTest, AMissingToolIsAnError) {
  ASSERT_THAT(syscalls::unlink(InTree("usr/sbin/mkfs.xfs")), IsOk());
  EXPECT_THAT(
      FstoolsArchive(root_, InTree("mke2fs.conf")),
      StatusIs(absl::StatusCode::kNotFound, HasSubstr("usr/sbin/mkfs.xfs")));
}

TEST_F(FstoolsArchiveTest, AMissingLibraryIsNamedWithTheFileThatNeedsIt) {
  ASSERT_THAT(syscalls::unlink(InTree(InLibraries("libcom_err.so.2"))), IsOk());
  EXPECT_THAT(FstoolsArchive(root_, InTree("mke2fs.conf")),
              StatusIs(absl::StatusCode::kNotFound,
                       HasSubstr("libext2fs.so.2 needs libcom_err.so.2")));
}

TEST_F(FstoolsArchiveTest, ALibraryThatCannotBeReadIsAnError) {
  EXPECT_THAT(ScriptWriteFile(InTree(InLibraries("libbad.so.1/file")), ""),
              IsOk());
  ASSERT_THAT(
      ScriptWriteFile(InTree("usr/sbin/mkfs.xfs"), SmallElf({"libbad.so.1"})),
      IsOk());
  EXPECT_THAT(FstoolsArchive(root_, InTree("mke2fs.conf")), Not(IsOk()));
}

TEST_F(FstoolsArchiveTest, ABrokenToolIsNamed) {
  std::string broken = SmallElf({"libc.so.6"});
  broken.resize(broken.size() - 1);
  ASSERT_THAT(ScriptWriteFile(InTree("usr/sbin/mkfs.xfs"), broken), IsOk());
  EXPECT_THAT(
      FstoolsArchive(root_, InTree("mke2fs.conf")),
      StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("mkfs.xfs")));
}

TEST_F(FstoolsArchiveTest, TheProgramSaysWhatIsWrong) {
  std::string program = ScriptPathFromEnv("MKFSTOOLS");
  EXPECT_THAT(RunScript(program, {}),
              IsOkAndHolds(FieldsAre(2, HasSubstr("usage: "))));
  EXPECT_THAT(
      RunScript(program, {root_, InTree("no_such.conf"), InTree("out")}),
      IsOkAndHolds(FieldsAre(1, HasSubstr("no_such.conf"))));
}

}  // namespace
}  // namespace dcfs
