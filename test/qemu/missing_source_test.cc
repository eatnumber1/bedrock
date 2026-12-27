// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A guest script that sources a library its archive lacks stops, loudly:
// guest/init runs the script with the guest's own shell, busybox ash, which
// ends a script at a `.` of a file that is not there, with status 2 and the
// file's name, and init turns a nonzero status into TEST-FAILED. Environment,
// from BUILD.bazel: BUSYBOX.
#include <sys/wait.h>

#include <string_view>

#include "absl/status/status_matchers.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/busybox_shell.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::testing::HasSubstr;
using ::testing::Not;

constexpr std::string_view kScript =
    ". \"$(dirname \"$0\")/library.sh\"\necho SCRIPT-WENT-ON\n";

TEST(MissingSourceTest, AScriptWithItsLibraryRuns) {
  ASSERT_OK_AND_ASSIGN(BusyboxShell shell, BusyboxShell::Create({"dirname"}));
  ASSERT_THAT(shell.WriteFile("test.sh", kScript), IsOk());
  ASSERT_THAT(shell.WriteFile("library.sh", "echo LIBRARY-SOURCED\n"), IsOk());
  ASSERT_OK_AND_ASSIGN(
      ShellRun run, shell.Sh("exec busybox sh \"$1\"", {shell.Path("test.sh")},
                             ShellCapture::kOutput));
  EXPECT_TRUE(WIFEXITED(run.wait_status));
  EXPECT_EQ(WEXITSTATUS(run.wait_status), 0);
  EXPECT_EQ(run.output, "LIBRARY-SOURCED\nSCRIPT-WENT-ON\n");
}

TEST(MissingSourceTest, AScriptWithoutItsLibraryStopsAndNamesIt) {
  ASSERT_OK_AND_ASSIGN(BusyboxShell shell, BusyboxShell::Create({"dirname"}));
  ASSERT_THAT(shell.WriteFile("test.sh", kScript), IsOk());
  ASSERT_OK_AND_ASSIGN(
      ShellRun run, shell.Sh("exec busybox sh \"$1\"", {shell.Path("test.sh")},
                             ShellCapture::kOutput));
  EXPECT_TRUE(WIFEXITED(run.wait_status));
  EXPECT_EQ(WEXITSTATUS(run.wait_status), 2) << run.output;
  EXPECT_THAT(run.output, HasSubstr("library.sh"));
  EXPECT_THAT(run.output, Not(HasSubstr("SCRIPT-WENT-ON")));
}

}  // namespace
}  // namespace dcfs
