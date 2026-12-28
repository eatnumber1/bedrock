// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The files that the guests of guest_run_example and guest_run_rootfs_example
// made, and what guest_run does with a guest that fails: $BUSYBOX's shell
// stands for it.
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::HasSubstr;
using ::testing::TempDir;

TEST(GuestRunTest, TheScriptReadsItsInputsAndMakesTheOutputs) {
  EXPECT_THAT(ReadFileToString(ScriptPathFromEnv("SORTED")),
              IsOkAndHolds("apple\nfig\npear\n"));
  EXPECT_THAT(ReadFileToString(ScriptPathFromEnv("USER_FILE")),
              IsOkAndHolds("0\n"));
}

TEST(GuestRunTest, TheScriptRunsInTheRootFileSystem) {
  EXPECT_THAT(ReadFileToString(ScriptPathFromEnv("ROOTFS_OUTPUT")),
              IsOkAndHolds("\nraep\nelppa\ngif"));
}

// Runs guest_run with `script` in the place of a guest: its $0 is the disk.
absl::StatusOr<ProgramRun> RunGuest(std::string_view script,
                                    std::string_view out) {
  std::string program = ScriptPathFromEnv("GUEST_RUN");
  std::vector<std::string> argv = {program,
                                   "--disk-mb=1",
                                   absl::StrCat("--out=one=", out),
                                   "--",
                                   ScriptPathFromEnv("BUSYBOX"),
                                   "sh",
                                   "-c",
                                   std::string(script),
                                   "{out-disk}"};
  return RunProgram(program, argv, Capture::kOutput);
}

TEST(GuestRunTest, AFileOfTheDiskIsWrittenOut) {
  std::string out = absl::StrCat(TempDir(), "/written");
  ASSERT_OK_AND_ASSIGN(
      ProgramRun run,
      RunGuest("cd $TEST_TMPDIR && echo 1 >one && tar -c ./one >$0", out));
  EXPECT_EQ(run.wait_status, 0) << run.output;
  EXPECT_EQ(run.output, "");
  EXPECT_THAT(ReadFileToString(out), IsOkAndHolds("1\n"));
}

TEST(GuestRunTest, AGuestThatFailsLeavesItsConsoleAndNoFile) {
  std::string out = absl::StrCat(TempDir(), "/failed");
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunGuest("cd $TEST_TMPDIR && echo 1 >one && "
                                "tar -c ./one >$0; echo the console; exit 3",
                                out));
  EXPECT_NE(run.wait_status, 0);
  EXPECT_THAT(run.output, HasSubstr("the console\n"));
  EXPECT_THAT(ReadFileToString(out), StatusIs(absl::StatusCode::kNotFound));
}

TEST(GuestRunTest, AGuestThatMakesNoFileFails) {
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunGuest("exit 0", absl::StrCat(TempDir(), "/missing")));
  EXPECT_NE(run.wait_status, 0);
  EXPECT_THAT(run.output, HasSubstr("the guest made no /out/one"));
}

// Without outputs the program has no disk, and writes what it makes itself. Its
// console is printed only if it fails.
//
// No proof was tried: it is what a process and its child do with a file and a
// pipe, and guest_run has no logic of its own there to take out and prove.
TEST(GuestRunTest, AProgramMayWriteItsOwnFile) {
  std::string program = ScriptPathFromEnv("GUEST_RUN");
  std::string out = absl::StrCat(TempDir(), "/own");
  auto run = [&](std::string_view script) {
    std::vector<std::string> argv = {
        program, "--", ScriptPathFromEnv("BUSYBOX"),
        "sh",    "-c", std::string(script)};
    return RunProgram(program, argv, Capture::kOutput);
  };
  ASSERT_OK_AND_ASSIGN(ProgramRun wrote,
                       run(absl::StrCat("echo console; echo 1 >", out)));
  EXPECT_EQ(wrote.wait_status, 0);
  EXPECT_EQ(wrote.output, "");
  EXPECT_THAT(ReadFileToString(out), IsOkAndHolds("1\n"));
  ASSERT_OK_AND_ASSIGN(ProgramRun failed, run("echo console; exit 1"));
  EXPECT_NE(failed.wait_status, 0);
  EXPECT_THAT(failed.output, HasSubstr("console\n"));
}

}  // namespace
}  // namespace dcfs
