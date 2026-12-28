// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The parts of guest/init (guest/init_main.cc) that need no guest: what it
// reads, and how it runs programs. What needs one is in every guest test, and
// in ram_disks_test and programs_rootfs_test.
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/environment.h"
#include "test/qemu/guest/init_programs.h"
#include "test/qemu/guest/init_ram_disks.h"
#include "test/qemu/guest/init_report.h"
#include "test/qemu/guest/init_systemd.h"
#include "test/qemu/guest/init_tools.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::Not;
using ::testing::Pair;

InitTools HostTools() { return {"/bin", Environment()}; }

TEST(KernelWordTest, IsTheValueOfTheWholeWord) {
  EXPECT_EQ(KernelWord("a dcfs_test=x.sh dcfs_cov=/dev/vda\n", "dcfs_cov"),
            "/dev/vda");
  EXPECT_EQ(KernelWord("xdcfs_cov=a dcfs_cover=b", "dcfs_cov"), "");
  EXPECT_EQ(KernelWord("dcfs_cov dcfs_test=x", "dcfs_cov"), "");
}

// As the kernel has it for its own words.
TEST(KernelWordTest, TheLastOfSeveralCounts) {
  EXPECT_EQ(KernelWord("dcfs_mem=1 dcfs_mem=2", "dcfs_mem"), "2");
}

TEST(InitToolsTest, AStatusIsAShells) {
  InitTools tools = HostTools();
  EXPECT_EQ(tools.Run({"sh", "-c", "exit 3"}), 3);
  EXPECT_EQ(tools.Run({"sh", "-c", "kill -KILL $$"}), 128 + 9);
  EXPECT_EQ(tools.Run({"no-such-program"}), 127);
}

TEST(InitToolsTest, AProgramHasTheVariablesOfNowAndNoOthers) {
  InitTools tools = HostTools();
  tools.Export("GIVEN", "1");
  tools.ExportDefault("GIVEN", "2");
  tools.ExportDefault("EMPTY", "3");
  ToolOutput output =
      tools.Read({"sh", "-c", "echo $GIVEN $EMPTY ${TEST_TMPDIR-none}"});
  EXPECT_EQ(output.status, 0);
  EXPECT_EQ(output.text, "1 3 none");
}

TEST(InitToolsTest, OutputGoesToTheFile) {
  std::string file = absl::StrCat(testing::TempDir(), "/output");
  ASSERT_THAT(WriteStringToFile(file, "longer than what follows"), IsOk());
  EXPECT_EQ(HostTools().Run({"sh", "-c", "pwd"},
                            {.output = file, .directory = "/usr"}),
            0);
  EXPECT_THAT(ReadFileToString(file), IsOkAndHolds("/usr\n"));
}

TEST(MakeDirectoriesTest, MakesThoseThatAreMissing) {
  std::string top = absl::StrCat(testing::TempDir(), "/a");
  std::string deep = absl::StrCat(top, "/b/c");
  EXPECT_THAT(MakeDirectories(deep), IsOk());
  EXPECT_THAT(MakeDirectories(deep), IsOk());
  EXPECT_THAT(ListTree(top),
              IsOkAndHolds(ElementsAre(absl::StrCat(top, "/b"), deep)));
  EXPECT_THAT(MakeDirectories("/proc/self/none"), testing::Not(IsOk()));
}

TEST(ParseProgramsTest, NamesAreTheProgramsAndTheirLinks) {
  ASSERT_OK_AND_ASSIGN(
      TestPrograms programs,
      ParsePrograms("program dcfs\nlink sbin/mount.dcfs dcfs\n"));
  EXPECT_THAT(programs.programs, ElementsAre("dcfs"));
  EXPECT_THAT(programs.links, ElementsAre(Pair("sbin/mount.dcfs", "dcfs")));
  EXPECT_THAT(programs.Names(), ElementsAre("dcfs", "mount.dcfs"));
  EXPECT_THAT(ParsePrograms("prog dcfs\n"),
              StatusIs(absl::StatusCode::kInvalidArgument));
}

TEST(LoaderScriptTest, KeepsTheNameAndTheArguments) {
  EXPECT_EQ(LoaderScript("ld-linux-x86-64.so.2", "mount.dcfs", "dcfs"),
            "#!/bin/sh\nexec /opt/dcfs-libs/ld-linux-x86-64.so.2 "
            "--argv0 mount.dcfs --library-path /opt/dcfs-libs "
            "/usr/local/bin/dcfs.real \"$@\"\n");
}

TEST(ParseRamDisksTest, ReadsTheRunnersWord) {
  ASSERT_OK_AND_ASSIGN(std::vector<RamDisk> disks,
                       ParseRamDisks("vdb:ext4:67108864,vdc:xfs:335544320"));
  ASSERT_THAT(disks, testing::SizeIs(2));
  EXPECT_EQ(disks[1].device, "vdc");
  EXPECT_EQ(disks[1].fstype, "xfs");
  EXPECT_EQ(disks[1].bytes, 335544320);
  for (std::string word : {"vdb:ext4", "vdb:ext4:64M", ""}) {
    EXPECT_THAT(ParseRamDisks(word),
                StatusIs(absl::StatusCode::kInvalidArgument))
        << word;
  }
}

TEST(MkfsCommandTest, HasTheOptionsOfEachFileSystem) {
  constexpr char kLoader[] = "lib/x86_64-linux-gnu/ld-linux-x86-64.so.2";
  constexpr char kPath[] = "lib/x86_64-linux-gnu:lib";
  EXPECT_THAT(
      MkfsCommand("ext4", "/f", ""),
      IsOkAndHolds(ElementsAre(kLoader, "--library-path", kPath, "sbin/mke2fs",
                               "-q", "-F", "-t", "ext4", "/f")));
  EXPECT_THAT(MkfsCommand("xfs", "/f", "-m,crc=1"),
              IsOkAndHolds(ElementsAre(kLoader, "--library-path", kPath,
                                       "sbin/mkfs.xfs", "-q", "-f", "-m",
                                       "crc=1", "/f")));
  EXPECT_THAT(MkfsCommand("btrfs", "/f", ""),
              IsOkAndHolds(ElementsAre(kLoader, "--library-path", kPath,
                                       "sbin/mkfs.btrfs", "-q", "-f", "/f")));
}

TEST(MkfsCommandTest, RefusesWhatItCannotMake) {
  EXPECT_THAT(MkfsCommand("xfs", "/f", ""),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("dcfs_xfs_mkfs=")));
  EXPECT_THAT(MkfsCommand("vfat", "/f", ""),
              StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("vfat")));
}

class InstallSystemdTestTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_THAT(MakeDirectories(Path("/etc/systemd/system/getty.target.wants")),
                IsOk());
    ASSERT_THAT(WriteStringToFile(Path(kGetty), ""), IsOk());
    ASSERT_THAT(InstallSystemdTest(root_, {"/bin/a_test", "dcfs"}), IsOk());
  }

  std::string Path(std::string_view path) const {
    return absl::StrCat(root_, path);
  }

  static constexpr std::string_view kGetty =
      "/etc/systemd/system/getty.target.wants/getty@tty1.service";
  static constexpr std::string_view kUnit =
      "/etc/systemd/system/dcfs-test.service";

  std::string root_ = absl::StrCat(
      testing::TempDir(), "/",
      testing::UnitTest::GetInstance()->current_test_info()->name());
};

TEST_F(InstallSystemdTestTest, TheUnitRunsTheTestOnTheConsole) {
  EXPECT_THAT(
      ReadFileToString(Path(kUnit)),
      IsOkAndHolds(AllOf(
          HasSubstr("\nExecStart=/usr/local/bin/guest_init /bin/a_test dcfs\n"),
          HasSubstr("\nTTYPath=/dev/console\n"))));
  // The unit is wanted by its link, which leads to it.
  EXPECT_THAT(ReadFileToString(Path("/etc/systemd/system/multi-user.target."
                                    "wants/dcfs-test.service")),
              IsOkAndHolds(HasSubstr("ExecStart=")));
}

TEST_F(InstallSystemdTestTest, NobodyCanLogIn) {
  EXPECT_THAT(
      syscalls::readlink(Path("/etc/systemd/system/serial-getty@.service")),
      IsOkAndHolds("/dev/null"));
  EXPECT_THAT(ReadFileToString(Path(kGetty)),
              StatusIs(absl::StatusCode::kNotFound));
}

TEST_F(InstallSystemdTestTest, ARebootKeepsWhatTheTestWrote) {
  EXPECT_THAT(ReadFileToString(Path("/etc/fstab")), IsOkAndHolds(""));
  EXPECT_THAT(ReadFileToString(Path("/etc/machine-id")),
              IsOkAndHolds(testing::SizeIs(33)));
  ASSERT_THAT(WriteStringToFile(Path("/etc/fstab"), "a line\n"), IsOk());
  EXPECT_THAT(InstallSystemdTest(root_, {"other.sh"}), IsOk());
  EXPECT_THAT(ReadFileToString(Path("/etc/fstab")), IsOkAndHolds("a line\n"));
  EXPECT_THAT(ReadFileToString(Path(kUnit)),
              IsOkAndHolds(HasSubstr("guest_init other.sh\n")));
}

// A directory with programs of the host under the names of a guest's.
class RunUnderSystemdTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(programs_, MakeTempDirectory(testing::TempDir(), "p"));
    ASSERT_THAT(Link("true", "systemctl"), IsOk());
  }
  void TearDown() override { RemoveAll(programs_); }

  absl::Status Link(std::string_view program, std::string_view name) {
    return BackingSymlinkat(absl::StrCat("/bin/", program), DirFd::kCwd,
                            absl::StrCat(programs_, "/", name));
  }
  const std::string &programs() const { return programs_; }
  // What the console says.
  std::string Run(const std::string &test) {
    testing::internal::CaptureStdout();
    EXPECT_THAT(RunUnderSystemd({test},
                                Environment::FromAssignments(
                                    {absl::StrCat("PATH=", programs_)}),
                                programs_),
                IsOk());
    return testing::internal::GetCapturedStdout();
  }

 private:
  std::string programs_;
};

TEST_F(RunUnderSystemdTest, TheVerdictIsTheTests) {
  ASSERT_THAT(Link("true", "mem_sampler"), IsOk());
  EXPECT_THAT(Run("/bin/true"), HasSubstr("ALL-TESTS-PASSED\n"));
  EXPECT_THAT(Run("/bin/false"), HasSubstr("TEST-FAILED\n"));
}

// Without a verdict and a reboot the guest would stand until its time limit.
TEST_F(RunUnderSystemdTest, ATestThatCannotRunHasFailed) {
  EXPECT_THAT(Run("/bin/true"),
              AllOf(HasSubstr("init: "), HasSubstr("TEST-FAILED\n"),
                    Not(HasSubstr("ALL-TESTS-PASSED"))));
}

TEST_F(RunUnderSystemdTest, ALineOfAnEarlierSamplerIsNotReported) {
  ASSERT_THAT(Link("true", "mem_sampler"), IsOk());
  std::string line = absl::StrCat(testing::TempDir(), "/memory_line");
  ASSERT_THAT(WriteStringToFile(line, "MEM of the boot\n"), IsOk());
  ASSERT_OK_AND_ASSIGN(MemorySampler sampler,
                       MemorySampler::Start({programs(), Environment()}, line,
                                            /*slow=*/false, {}));
  EXPECT_EQ(sampler.LastLine(), "");
}

}  // namespace
}  // namespace dcfs
