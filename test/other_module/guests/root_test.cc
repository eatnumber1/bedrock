// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a test may do in a guest and not on the machine: it is root, on a disk
// of its own.
#include <string>
#include <vector>

#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gtest/gtest.h"

namespace other {
namespace {

TEST(RootTest, IsRootOnItsOwnDisk) {
  EXPECT_EQ(bedrock::syscalls::geteuid(), 0);
  std::string file = testing::TempDir() + "/file";
  ASSERT_TRUE(bedrock::WriteStringToFile(file, "text").ok());
  ASSERT_OK_AND_ASSIGN(std::string text, bedrock::ReadFileToString(file));
  EXPECT_EQ(text, "text");
}

TEST(RootTest, RunsAProgramOfThisModule) {
  std::vector<std::string> argv = {"whoami"};
  ASSERT_OK_AND_ASSIGN(bedrock::ProgramRun run,
                       bedrock::RunProgram("/test/data/whoami", argv,
                                           bedrock::Capture::kStdout));
  EXPECT_EQ(run.output, "uid 0\n");
}

}  // namespace
}  // namespace other
