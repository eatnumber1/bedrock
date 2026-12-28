// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A program that qemu_cc_test's `programs` puts in the guest: it is where the
// macro says and runs, and guest/init, which measures the daemons and stops the
// programs, knows its name.
#include <sys/wait.h>

#include <string>
#include <vector>

#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gtest/gtest.h"
#include "test/qemu/test_environment_value.h"

namespace dcfs {
namespace {

TEST(ProgramsTest, TheProgramRuns) {
  std::vector<std::string> argv = {"greeting"};
  ASSERT_OK_AND_ASSIGN(ProgramRun run, RunProgram("/test/data/greeting", argv,
                                                  Capture::kOutput));
  ASSERT_TRUE(WIFEXITED(run.wait_status)) << run.wait_status;
  EXPECT_EQ(WEXITSTATUS(run.wait_status), 0);
  EXPECT_EQ(run.output, "hello from greeting\n");
}

TEST(ProgramsTest, GuestInitKnowsItsName) {
  std::vector<std::string> argv = {"cat", "/programs"};
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunProgram("/bin/cat", argv, Capture::kOutput));
  EXPECT_EQ(run.output, "program greeting\n");
}

// ThreadSanitizer keeps a file open there, which on the disk of $TEST_TMPDIR
// would hold it from a freeze or a remount.
TEST(ProgramsTest, TemporaryFilesAreOnNoDiskOfATest) {
  EXPECT_EQ(TestEnvironmentValue("TMPDIR"), "/tmp");
}

}  // namespace
}  // namespace dcfs
