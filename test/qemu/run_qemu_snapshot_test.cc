// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// When run_qemu --snapshot resumes the saved guest, and when it boots instead
// and says why (README.md, "Guests from a snapshot"). A fake qemu records its
// command line; snapshot_test has the real one.
//
// No proof: tried taking the choice out, and that part is proved
// (snapshot_choice). What is left is how the program finds each fact, in the
// environment, a device and archives, and what it then runs. Each case below is
// for one fact, and crux-llvm has no stand-in for a process and its files.
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/gzip_member.h"
#include "test/qemu/run_qemu_fake.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::Contains;
using ::testing::ContainsRegex;
using ::testing::HasSubstr;
using ::testing::Not;

constexpr std::string_view kPassed =
    "MEM total=268435456 min_avail=200000000 peak_used=50000000 "
    "peak_shmem=1000000\nDCFS-TEST-EXIT=0\n";

class RunQemuSnapshotTest : public RunQemuFake {
 protected:
  void SetUp() override {
    RunQemuFake::SetUp();
    ASSERT_OK_AND_ASSIGN(files_, GzipMember("the test's files"));
    ASSERT_THAT(WriteStringToFile(Path("test.cpio.gz"), files_), IsOk());
    flags_ = absl::StrCat("--snapshot ", Path("saved"), " --test-archive ",
                          Path("test.cpio.gz"), " ");
  }

  std::string Path(std::string_view name) { return (work_ / name).string(); }

  std::string files_;  // as --test-archive has them

  // Runs a unit test with the variables `env`; what run_qemu printed.
  std::string Boot(std::string_view env, int expected_status = 0) {
    env_ = absl::StrCat("FAKE_QEMU_ARGS=", Path("args"),
                        " DCFS_KVM_DEVICE=", Path("no-such-device"), " ", env,
                        " ");
    int status = -1;
    RemoveAll(Path("args"));  // which the fake appends to
    std::string out = Run("--unit", kPassed, &status);
    EXPECT_EQ(status == 0, expected_status == 0) << out;
    return out;
  }

  std::vector<std::string> QemuArguments() {
    absl::StatusOr<std::string> arguments = ReadFileToString(Path("args"));
    if (!arguments.ok()) {
      ADD_FAILURE() << "QEMU's arguments: " << arguments.status();
      return {};
    }
    return absl::StrSplit(*arguments, '\n');
  }

  // Expects a boot of the whole image, which `why` is the reason of.
  void ExpectBoot(const std::string &out, std::string_view why) {
    EXPECT_THAT(out, HasSubstr(absl::StrCat(
                         "run-qemu.sh: the guest boots, without its snapshot: ",
                         why, "\n")));
    EXPECT_THAT(QemuArguments(), Not(Contains("-incoming")));
    // The image of the saved guest, which is empty here, and the test's files.
    std::string image = Path("initramfs-with-modules.cpio.gz");
    EXPECT_THAT(QemuArguments(), Contains(image));
    EXPECT_THAT(ReadFileToString(image), IsOkAndHolds(files_));
  }
};

TEST_F(RunQemuSnapshotTest, AGuestOfTcgResumes) {
  std::string out = Boot("");
  EXPECT_THAT(out, HasSubstr("the guest resumes from a snapshot"));
  EXPECT_THAT(QemuArguments(), Contains(absl::StrCat("file:", Path("saved"))));
  // The image that the saved guest booted, without the test's files.
  EXPECT_THAT(QemuArguments(), Contains(Path("initrd")));
}

TEST_F(RunQemuSnapshotTest, AGuestOfKvmBoots) {
  ASSERT_THAT(WriteStringToFile(Path("kvm"), ""), IsOk());
  ExpectBoot(Boot(absl::StrCat("DCFS_KVM_DEVICE=", Path("kvm"))),
             "it is one of a TCG guest");
}

struct Knob {
  std::string_view name;
  std::string_view variable;
  std::string_view why;
};

class KnobTest : public RunQemuSnapshotTest,
                 public testing::WithParamInterface<Knob> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(KnobTest, MakesTheGuestBoot) {
  ExpectBoot(Boot(GetParam().variable), GetParam().why);
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(RunQemuSnapshotTest, KnobTest,
                         testing::Values(Knob{.name = "Memory",
                                              .variable = "DCFS_MEM=256",
                                              .why = "DCFS_MEM is set"},
                                         Knob{.name = "Noisy",
                                              .variable = "DCFS_NOISY=1",
                                              .why = "the guest has 2 CPUs"},
                                         Knob{.name = "Off",
                                              .variable = "DCFS_SNAPSHOT=0",
                                              .why = "DCFS_SNAPSHOT=0"}),
                         [](const testing::TestParamInfo<Knob> &knob) {
                           return std::string(knob.param.name);
                         });

TEST_F(RunQemuSnapshotTest, AKnobThatIsNoNumberIsRefused) {
  EXPECT_THAT(Boot("DCFS_SNAPSHOT=no", /*expected_status=*/1),
              HasSubstr("DCFS_SNAPSHOT='no' is not 0 or 1"));
}

TEST_F(RunQemuSnapshotTest, AWordForTheKernelMakesItBoot) {
  absl::StrAppend(&flags_, "--cmdline dcfs_ours=1 ");
  EXPECT_THAT(Boot(""), HasSubstr("the guest resumes from a snapshot"));
  absl::StrAppend(&flags_, "--cmdline maxcpus=1 ");
  ExpectBoot(Boot(""), "the kernel has to read maxcpus=1");
}

TEST_F(RunQemuSnapshotTest, AnArchiveForTheBootMakesItBoot) {
  // A file of its own, "a", after the header of an archive's entry.
  constexpr int kHeaderBytes = 110;
  ASSERT_OK_AND_ASSIGN(
      std::string archive,
      GzipMember(absl::StrCat(std::string(kHeaderBytes, '0'), "a")));
  ASSERT_THAT(WriteStringToFile(Path("modules"), archive), IsOk());
  absl::StrAppend(&flags_, "--modules ", Path("modules"), " ");
  std::string out = Boot("");
  EXPECT_THAT(out,
              HasSubstr(absl::StrCat("without its snapshot: ", Path("modules"),
                                     " has files for the boot")));
  EXPECT_THAT(QemuArguments(), Not(Contains("-incoming")));
}

TEST_F(RunQemuSnapshotTest, ADeviceThatTheSavedGuestLacksIsRefused) {
  absl::StrAppend(&flags_, "--kill-on NOW ");
  EXPECT_THAT(Boot("", /*expected_status=*/1),
              HasSubstr("--snapshot and --save-snapshot are for --unit"));
}

// The kernel of a busy machine can fail to measure the TSC and give it up, and
// the snapshot would keep that for every test.
TEST_F(RunQemuSnapshotTest, TheSavedGuestIsToldTheRateOfTheTsc) {
  flags_ = absl::StrCat("--save-snapshot ", Path("new"), " ");
  // The fake has no monitor, so there is nothing to save.
  Boot("", /*expected_status=*/1);
  EXPECT_THAT(QemuArguments(),
              Contains(ContainsRegex("dcfs_snapshot=.* tsc_early_khz=[1-9]")));
}

}  // namespace
}  // namespace dcfs
