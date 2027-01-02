// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// No proof: it is what the kernel does with a signal. Tried: none, as crux-llvm
// runs no system call.
#include "bedrock/stop_signals.h"

#include <sys/poll.h>

#include <array>
#include <csignal>

#include "absl/status/status_matchers.h"
#include "absl/time/time.h"
#include "bedrock/fd.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;

class StopSignalsTest : public ::testing::TestWithParam<int> {};

// If it were not received so, it would end the test.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(StopSignalsTest, CanBeReadOnceTheyCame) {
  ASSERT_OK_AND_ASSIGN(FileDescriptor stop, ReceiveStopSignals());
  std::array<syscalls::PollEntry, 1> entries = {
      {{.fd = stop, .events = POLLIN}}};
  EXPECT_THAT(syscalls::poll(entries, absl::ZeroDuration()), IsOkAndHolds(0));
  ASSERT_EQ(std::raise(GetParam()), 0);
  EXPECT_THAT(syscalls::poll(entries, absl::ZeroDuration()), IsOkAndHolds(1));
  // It has to be gone before the next test.
  EXPECT_THAT(syscalls::signalfd_read(stop), IsOkAndHolds(GetParam()));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(Signals, StopSignalsTest,
                         ::testing::Values(SIGINT, SIGTERM));

}  // namespace
}  // namespace bedrock
