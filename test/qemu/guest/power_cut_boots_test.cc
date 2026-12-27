// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A test with `power_cut` (qemu_cc_test.bzl) boots twice over the same disk:
// what the first boot synced is there in the second, after the host killed the
// machine.
#include <cstdio>
#include <ctime>
#include <string>

#include "absl/status/status_matchers.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/guest/guest.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::HasSubstr;

// How long the first boot waits for the kill. A wait with no end would be a
// deadlock to the guest's detector (guest/deadlock.h), which cannot see the
// host.
constexpr time_t kWaitForTheKillSeconds = 600;

TEST(PowerCutBootsTest, KeepsWhatWasSynced) {
  std::string file = absl::StrCat(TestTmp(), "/synced");
  ASSERT_OK_AND_ASSIGN(std::string cmdline, ReadFileToString("/proc/cmdline"));
  ASSERT_THAT(cmdline, HasSubstr("dcfs_scenario=KeepsWhatWasSynced"));
  if (absl::StrContains(cmdline, "dcfs_boot=2")) {
    EXPECT_THAT(ReadFileToString(file), IsOkAndHolds("before the cut"));
    return;
  }
  ASSERT_THAT(WriteStringToFile(file, "before the cut"), IsOk());
  syscalls::sync();
  ASSERT_GT(absl::PrintF("DCFS-POWER-CUT-NOW\n"), 0);
  ASSERT_EQ(std::fflush(stdout), 0);
  EXPECT_THAT(
      syscalls::nanosleep({.tv_sec = kWaitForTheKillSeconds, .tv_nsec = 0}),
      IsOk());
  FAIL() << "QEMU was not killed";
}

}  // namespace
}  // namespace dcfs
