// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a guest made for this module as a build step.
#include "absl/status/status_matchers.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"

namespace {

using ::absl_testing::IsOkAndHolds;

TEST(MadeTest, TheGuestReadItsInputAndRanTheProgram) {
  EXPECT_THAT(dcfs::ReadFileToString(dcfs::ScriptPathFromEnv("MADE")),
              IsOkAndHolds("Who runs this?\nuid 0\n"));
}

TEST(MadeTest, TheGuestRanAProgramOfThePackages) {
  EXPECT_THAT(dcfs::ReadFileToString(dcfs::ScriptPathFromEnv("HELLO")),
              IsOkAndHolds("Hello, world!\n"));
}

}  // namespace
