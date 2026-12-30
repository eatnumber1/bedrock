// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest_trial.h"

#include "gtest/gtest.h"

namespace dcfs {
namespace {

// No proof: tried none with Crux. Proving the accumulation would miss
// the runners' concrete log syntax and gtest's repeated skip line.
TEST(GuestTrialTest, UsesDistinctCasesAndHostTime) {
  GuestTrialStats stats = ReadGuestTrialStats(
      "\x1b[32m[ RUN      ] \x1b[mTest.Example\r\n"
      "[  SKIPPED ] Test.Example (10000 ms)\n"
      "[  SKIPPED ] 1 test, listed below:\n"
      "[  SKIPPED ] Test.Example\n"
      "GUEST-TIMES wall=10.00 clock=virtual\n"
      "uml_runner: guest wall 0.5 s, wait status 0\n"
      "[ RUN      ] Test.Example\n"
      "[  SKIPPED ] Test.Example (10000 ms)\n"
      "TEST another PASS\n"
      "TEST missing SKIP (not supported)\n"
      "run-qemu.sh: time: guest wall 1.2 s, host CPU 0.8 s\n");
  EXPECT_EQ(stats.cases, 3U);
  EXPECT_EQ(stats.skips, 2U);
  EXPECT_EQ(stats.real_seconds, 1.7);
}

}  // namespace
}  // namespace dcfs
