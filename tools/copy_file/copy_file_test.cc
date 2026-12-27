// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs the program copy_file.
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/environment.h"
#include "bedrock/fd.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::HasSubstr;

absl::StatusOr<ProgramRun> CopyFile(std::string_view from,
                                    std::string_view to) {
  absl::flat_hash_map<std::string, std::string> environment;
  ASSIGN_OR_RETURN(environment, ReadEnvironment());
  std::string program = environment["COPY_FILE"];
  std::vector<std::string> argv = {program, std::string(from), std::string(to)};
  return RunProgram(program, argv, Capture::kOutput);
}

std::string At(std::string_view name) {
  return absl::StrCat(testing::TempDir(), "/", name);
}

// A remote build knows from its permissions that a file is a program.
TEST(CopyFileTest, CopiesTheBytesAndThePermissions) {
  constexpr mode_t kProgram = 0555;
  constexpr mode_t kPermissions = 0777;
  using std::string_literals::operator""s;
  std::string bytes = "with a NUL\0and a line\n"s;
  ASSERT_THAT(WriteStringToFile(At("from"), bytes), IsOk());
  ASSERT_THAT(BackingFchmodat(DirFd::kCwd, At("from"), kProgram, /*flags=*/0),
              IsOk());
  ASSERT_OK_AND_ASSIGN(ProgramRun run, CopyFile(At("from"), At("to")));
  EXPECT_EQ(run.wait_status, 0) << run.output;
  EXPECT_THAT(ReadFileToString(At("to")), IsOkAndHolds(bytes));
  ASSERT_OK_AND_ASSIGN(struct stat copy, BackingFstatat(DirFd::kCwd, At("to")));
  EXPECT_EQ(copy.st_mode & kPermissions, kProgram);
}

TEST(CopyFileTest, FailsWithoutAFile) {
  ASSERT_OK_AND_ASSIGN(ProgramRun run, CopyFile(At("missing"), At("unmade")));
  EXPECT_EQ(WEXITSTATUS(run.wait_status), 1);
  EXPECT_THAT(run.output, HasSubstr("missing"));
}

}  // namespace
}  // namespace bedrock
