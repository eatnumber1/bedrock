// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs the program capture (capture_main.cc) on the machine's shell.
#include <sys/wait.h>

#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/environment.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::HasSubstr;

struct Captured {
  int status;
  std::string said;
  std::string file;
};

absl::StatusOr<Captured> CaptureOf(std::string_view largest,
                                   std::string_view script) {
  absl::flat_hash_map<std::string, std::string> environment;
  ASSIGN_OR_RETURN(environment, ReadEnvironment());
  std::string program = environment["CAPTURE"];
  std::string file = absl::StrCat(testing::TempDir(), "/captured.txt");
  std::vector<std::string> argv = {program,   file, std::string(largest),
                                   "/bin/sh", "-c", std::string(script)};
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(program, argv, Capture::kOutput));
  ASSIGN_OR_RETURN(std::string text, ReadFileToString(file));
  return Captured{
      .status = WEXITSTATUS(run.wait_status), .said = run.output, .file = text};
}

TEST(CaptureTest, TheFileHasBothOutputs) {
  ASSERT_OK_AND_ASSIGN(Captured run, CaptureOf("0", "echo out; echo err >&2"));
  EXPECT_EQ(run.status, 0);
  EXPECT_EQ(run.said, "");
  EXPECT_EQ(run.file, "out\nerr\n");
}

TEST(CaptureTest, AStatusUpToTheLargestPasses) {
  ASSERT_OK_AND_ASSIGN(Captured run, CaptureOf("1", "echo found; exit 1"));
  EXPECT_EQ(run.status, 0);
  EXPECT_EQ(run.file, "found\n");
}

TEST(CaptureTest, AStatusOverTheLargestFailsAndSaysTheOutput) {
  ASSERT_OK_AND_ASSIGN(Captured run, CaptureOf("1", "echo broken; exit 2"));
  EXPECT_EQ(run.status, 1);
  EXPECT_EQ(run.said, "broken\n/bin/sh ended with 2\n");
}

TEST(CaptureTest, ASignalFails) {
  ASSERT_OK_AND_ASSIGN(Captured run, CaptureOf("1", "kill -SEGV $$"));
  EXPECT_EQ(run.status, 1);
  EXPECT_THAT(run.said, HasSubstr("ended with 139"));
}

TEST(CaptureTest, AnyStatusPassesAndIsTheLastLine) {
  ASSERT_OK_AND_ASSIGN(Captured run, CaptureOf("any", "echo no; exit 3"));
  EXPECT_EQ(run.status, 0);
  EXPECT_EQ(run.file, "no\nstatus: 3\n");
}

TEST(CaptureTest, TheInputIsEmpty) {
  ASSERT_OK_AND_ASSIGN(Captured run, CaptureOf("0", "cat; echo end"));
  EXPECT_EQ(run.file, "end\n");
}

}  // namespace
}  // namespace bedrock
