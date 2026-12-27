// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// run_qemu's verdict on a guest that a power cut was to end, when something
// else ended it, and on a flight check that fails. A fake qemu (fake_qemu.cc)
// prints the canned logs and is the flight check; nothing here needs root or a
// kernel. Environment, from BUILD.bazel: RUN_QEMU, FAKE_QEMU.
#include <string>
#include <string_view>

#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/run_qemu_fake.h"

namespace dcfs {
namespace {

using ::testing::HasSubstr;

constexpr std::string_view kCut = "KILL-NOW\n";
constexpr std::string_view kPassed =
    "MEM total=268435456 min_avail=200000000 peak_used=50000000 "
    "peak_shmem=1000000\nALL-TESTS-PASSED\n";

class RunQemuCutTest : public RunQemuFake {
 protected:
  // What run_qemu prints of a run over `log`, which must fail.
  std::string Failure(std::string_view log) {
    int status = 0;
    std::string out = Run("boot.sh", log, &status);
    EXPECT_NE(status, 0) << out;
    return out;
  }
};

// The marker of a guest that has already ended is read after its end.
TEST_F(RunQemuCutTest, AGuestThatEndedByItselfWasNotCut) {
  env_ = "FAKE_QEMU_LAST_WORDS=1 ";
  flags_ = "--kill-on KILL-NOW ";
  EXPECT_THAT(Failure(kCut),
              HasSubstr("== RESULT: FAIL (QEMU was not killed at the cut"));
}

// The guest prints its marker only once the limit has ended it.
TEST_F(RunQemuCutTest, TheLimitBeforeTheMarkerIsReadIsAHang) {
  env_ = "TIMEOUT=1 FAKE_QEMU_LAST_WORDS=1 FAKE_QEMU_STAYS_AT=console=ttyS0 ";
  flags_ = "--kill-on KILL-NOW ";
  EXPECT_THAT(Failure(kCut),
              HasSubstr("== RESULT: HANG-SUSPECTED (guest limit 1 s, before "
                        "the cut was read"));
}

TEST_F(RunQemuCutTest, AFailedFlightCheckFailsABootThatWasCut) {
  env_ = "FAKE_QEMU_STAYS_AT=console=ttyS0 ";
  flags_ = absl::StrCat("--kill-on KILL-NOW --flight-check ",
                        Absolute(Variable("FAKE_QEMU")), " ");
  EXPECT_THAT(Failure(kCut), HasSubstr("== RESULT: FAIL (flight check"));
}

TEST_F(RunQemuCutTest, AFailedFlightCheckFailsABootThatPassed) {
  flags_ =
      absl::StrCat("--flight-check ", Absolute(Variable("FAKE_QEMU")), " ");
  EXPECT_THAT(Failure(kPassed), HasSubstr("== RESULT: FAIL (flight check"));
}

}  // namespace
}  // namespace dcfs
