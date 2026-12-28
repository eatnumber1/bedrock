// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Guests from a snapshot (README.md): two guests that resumed from the one of
// the unit tests, beside one that booted. They run on a real QEMU under TCG.
//
// No proof: tried the part that is ours alone, which guests resume, and it is
// proved (snapshot_choice). This is what QEMU's migration and the kernel's
// timekeeping and random number generator really do with a saved machine. A
// stand-in for them could only assume what these cases check.
#include <cstdint>
#include <ctime>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "absl/time/time.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/spawn.h"
#include "test/qemu/test_environment_value.h"
#include "test/qemu/tsc_meter.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::testing::Contains;
using ::testing::HasSubstr;
using ::testing::Not;

struct Guest {
  absl::btree_map<std::string, std::string> facts;  // guest_facts_main.cc
  std::string output;
  absl::Time before;
  absl::Time after;
};

int64_t Number(const Guest &guest, const std::string &fact) {
  int64_t number = 0;
  EXPECT_TRUE(absl::SimpleAtoi(guest.facts.at(fact), &number)) << guest.output;
  return number;
}

absl::Time Now() {
  absl::StatusOr<struct timespec> now =
      // NOLINTNEXTLINE(misc-include-cleaner): <ctime> has it
      syscalls::clock_gettime(CLOCK_REALTIME);
  if (!now.ok()) {
    ADD_FAILURE() << "the clock: " << now.status();
    return absl::InfinitePast();
  }
  return absl::TimeFromTimespec(*now);
}

std::string Path(std::string_view name) { return TestEnvironmentValue(name); }

// Runs run_qemu for a unit test's guest under TCG, with `options` more.
absl::StatusOr<SpawnResult> RunQemu(
    std::string_view name,
    const std::vector<std::pair<std::string, std::string>> &options,
    std::vector<std::pair<std::string, std::string>> variables) {
  std::string directory = absl::StrCat(testing::TempDir(), "/", name);
  EXPECT_THAT(MakeDirectory(directory), IsOk());
  variables.insert(variables.end(), {{"DCFS_FORCE_TCG", "1"},
                                     {"TEST_TMPDIR", directory},
                                     {"TEST_UNDECLARED_OUTPUTS_DIR", ""}});
  std::vector<std::string> argv = {Path("HOST_SH_LAUNCHER"), Path("RUN_QEMU"),
                                   "--unit"};
  for (const auto &[option, variable] :
       {std::pair<std::string_view, std::string_view>{"--qemu", "QEMU"},
        {"--qboot", "QBOOT"},
        {"--mke2fs", "MKE2FS"},
        {"--mke2fs-conf", "MKE2FS_CONF"},
        {"--mkfs-xfs", "MKFS_XFS"},
        {"--mkfs-btrfs", "MKFS_BTRFS"}}) {
    argv.insert(argv.end(), {std::string(option), Path(variable)});
  }
  for (const auto &[option, value] : options) {
    argv.insert(argv.end(), {option, value});
  }
  argv.insert(argv.end(), {Path("KERNEL"), Path("BASE")});
  return Spawn(argv[0], argv, {.environment = std::move(variables)});
}

class SnapshotTest : public testing::Test {
 protected:
  // The guests are of the whole suite: each takes a second or more.
  static void SetUpTestSuite() {
    ASSERT_OK_AND_ASSIGN(TscMeter meter, TscMeter::Start());
    first_ = new Guest(Run("1", {}));
    second_ = new Guest(Run("2", {}));
    booted_ = new Guest(Run("3", {{"DCFS_SNAPSHOT", "0"}}));
    ASSERT_OK_AND_ASSIGN(host_khz_, meter.Khz());
  }

  // Runs guest_facts as qemu_cc_test does, as a shard: the guest's kernel
  // command line has words of this run.
  static Guest Run(std::string_view name,
                   std::vector<std::pair<std::string, std::string>> variables) {
    variables.insert(
        variables.end(),
        {{"TEST_SHARD_INDEX", "1"},
         {"TEST_SHARD_STATUS_FILE", absl::StrCat(testing::TempDir(), "/shard")},
         {"TEST_TOTAL_SHARDS", "3"}});
    Guest guest;
    guest.before = Now();
    absl::StatusOr<SpawnResult> run =
        RunQemu(name,
                {{"--snapshot", Path("SNAPSHOT")},
                 {"--test-archive", Path("TEST_ARCHIVE")}},
                std::move(variables));
    guest.after = Now();
    if (!run.ok()) {
      ADD_FAILURE() << "run_qemu: " << run.status();
      return guest;
    }
    guest.output = run->output;
    EXPECT_EQ(run->wait_status, 0) << guest.output;
    for (std::string_view line : absl::StrSplit(guest.output, '\n')) {
      if (!absl::ConsumePrefix(&line, "FACT ")) continue;
      guest.facts.insert(absl::StrSplit(absl::StripAsciiWhitespace(line),
                                        absl::MaxSplits(' ', 1)));
    }
    return guest;
  }

  static std::vector<std::string> Words(const Guest &guest,
                                        const std::string &fact) {
    return absl::StrSplit(guest.facts.at(fact), ' ');
  }

  static Guest *first_;
  static Guest *second_;
  static Guest *booted_;
  // The rate of the TSC while the guests ran, by the host.
  static double host_khz_;
};

Guest *SnapshotTest::first_ = nullptr;
Guest *SnapshotTest::second_ = nullptr;
Guest *SnapshotTest::booted_ = nullptr;
double SnapshotTest::host_khz_ = 0;

TEST_F(SnapshotTest, TheLogSaysHowTheGuestStarted) {
  EXPECT_THAT(first_->output,
              HasSubstr("run-qemu.sh: the guest resumes from a snapshot"));
  EXPECT_THAT(first_->output, HasSubstr("init: resumed from a snapshot"));
  EXPECT_THAT(booted_->output,
              HasSubstr("run-qemu.sh: the guest boots, without its snapshot: "
                        "DCFS_SNAPSHOT=0"));
  EXPECT_THAT(booted_->output, Not(HasSubstr("init: resumed")));
}

TEST_F(SnapshotTest, TheCommandLineIsTheRunsOwn) {
  EXPECT_EQ(first_->facts.at("cmdline"), booted_->facts.at("cmdline"));
  EXPECT_THAT(Words(*first_, "cmdline"), Contains("GTEST_SHARD_INDEX=1"));
}

TEST_F(SnapshotTest, TheTestHasTheEnvironmentOfABoot) {
  EXPECT_THAT(
      Words(*first_, "environment"),
      testing::UnorderedElementsAreArray(Words(*booted_, "environment")));
  EXPECT_THAT(Words(*first_, "environment"), Contains("GTEST_SHARD_INDEX=1"));
}

TEST_F(SnapshotTest, TheDiskOfTheRunIsGone) {
  EXPECT_EQ(first_->facts.at("disks"), booted_->facts.at("disks"));
}

TEST_F(SnapshotTest, EachGuestHasRandomNumbersOfItsOwn) {
  EXPECT_NE(first_->facts.at("boot_id"), second_->facts.at("boot_id"));
}

TEST_F(SnapshotTest, TheWallClockIsTheHosts) {
  for (const Guest *guest : {first_, second_}) {
    // The guest prints whole seconds.
    absl::Time wall = absl::FromUnixSeconds(Number(*guest, "wall"));
    EXPECT_GE(wall, guest->before - absl::Seconds(1));
    EXPECT_LE(wall, guest->after);
  }
}

// A guest under TCG has the TSC of its machine, and the snapshot may be of
// another with another rate: a clock that went on at that one would be wrong by
// their ratio.
TEST_F(SnapshotTest, TheClockHasTheRateOfThisMachine) {
  EXPECT_EQ(first_->facts.at("clocksource"), "tsc-resumed");
  EXPECT_NE(booted_->facts.at("clocksource"), "tsc-resumed");
  // chosen: a hundredth, more than two measurements differ by, and less than
  // two kinds of machine do (2700 and 2800 MHz).
  constexpr double kTolerance = 0.01;
  EXPECT_NEAR(static_cast<double>(Number(*first_, "tsc_khz")), host_khz_,
              host_khz_ * kTolerance);
}

// Bazel's cache would give such a snapshot to every test.
TEST(SaveSnapshotTest, AGuestWithoutATscIsNotSaved) {
  std::string snapshot = absl::StrCat(testing::TempDir(), "/no-tsc.snapshot");
  ASSERT_OK_AND_ASSIGN(SpawnResult run, RunQemu("4",
                                                {{"--save-snapshot", snapshot},
                                                 {"--cmdline", "tsc=unstable"}},
                                                {}));
  EXPECT_NE(run.wait_status, 0);
  EXPECT_THAT(run.output,
              HasSubstr("the guest's kernel gave up the machine's TSC"));
}

}  // namespace
}  // namespace dcfs
