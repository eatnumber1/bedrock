// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// That an action can't change its inputs (own_user.bzl), tried on one that no
// other target has.
// No proof: it is BuildBuddy's machine and the kernel that refuse, and a proof
// of ours has neither.
#include <fcntl.h>
#include <sys/types.h>

#include <array>
#include <string>

#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::AllOf;
using ::testing::Ne;
using ::testing::Not;

TEST(OwnUserTest, AnInputCannotBeChanged) {
  std::string input = TestArgumentPath("input");
  ASSERT_OK_AND_ASSIGN(std::string before, ReadFileToString(input));
  ASSERT_OK_AND_ASSIGN(struct stat attributes,
                       BackingFstatat(DirFd::kCwd, input));
  constexpr mode_t kEveryoneWrites = 0777;
  EXPECT_THAT(BackingOpenat(DirFd::kCwd, input, O_WRONLY | O_APPEND),
              Not(IsOk()));
  EXPECT_THAT(BackingOpenat(DirFd::kCwd, input, O_WRONLY | O_TRUNC),
              Not(IsOk()));
  // After the others, which nothing would refuse once this is done.
  EXPECT_THAT(BackingFchmodat(DirFd::kCwd, input, kEveryoneWrites, /*flags=*/0),
              Not(IsOk()));
  EXPECT_THAT(ReadFileToString(input), IsOkAndHolds(before));
  ASSERT_OK_AND_ASSIGN(struct stat after, BackingFstatat(DirFd::kCwd, input));
  EXPECT_EQ(after.st_mode, attributes.st_mode);

  // That input came from Bazel and is root's. What another action wrote is that
  // action's, now and then, so it may not be the user of this one.
  std::string written = absl::StrCat(testing::TempDir(), "/user");
  std::string program = TestArgumentPath("write_user");
  std::array<std::string, 2> argv = {program, written};
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunProgram(program, argv, Capture::kNothing));
  ASSERT_EQ(run.wait_status, 0);
  ASSERT_THAT(ReadFileToString(written),
              IsOkAndHolds(absl::StrCat(syscalls::geteuid())));
  EXPECT_THAT(
      ReadFileToString(TestArgumentPath("another_user")),
      IsOkAndHolds(AllOf(Ne(absl::StrCat(syscalls::geteuid())), Ne("0"))));
}

}  // namespace
}  // namespace bedrock
