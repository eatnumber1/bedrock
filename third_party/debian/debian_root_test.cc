// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs copy_file, which needs no loader, in a tree of its own: what it can copy
// is what a program sees.
#include <sys/types.h>
#include <sys/wait.h>

#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/environment.h"
#include "bedrock/fd.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::HasSubstr;

class DebianRootTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(environment_, ReadEnvironment());
    directory_ = absl::StrCat(
        testing::TempDir(), "/",
        testing::UnitTest::GetInstance()->current_test_info()->name());
    ASSERT_THAT(MakeDirectory(directory_), IsOk());
    ASSERT_THAT(MakeTree(), IsOk());
  }

  absl::Status MakeTree() {
    constexpr mode_t kProgram = 0555;
    RETURN_IF_ERROR(MakeDirectory(Tree()));
    RETURN_IF_ERROR(MakeDirectory(absl::StrCat(Tree(), "/usr")));
    for (std::string_view name : {"bin", "sbin", "lib", "lib64"}) {
      std::string path = absl::StrCat(Tree(), "/usr/", name);
      RETURN_IF_ERROR(MakeDirectory(path));
      RETURN_IF_ERROR(WriteStringToFile(absl::StrCat(path, "/which"), name));
    }
    ASSIGN_OR_RETURN(std::string program,
                     ReadFileToString(environment_["COPY_FILE"]));
    std::string copy = absl::StrCat(Tree(), "/usr/bin/sh");
    RETURN_IF_ERROR(WriteStringToFile(copy, program));
    return BackingFchmodat(DirFd::kCwd, copy, kProgram, /*flags=*/0);
  }

  std::string Tree() const { return absl::StrCat(directory_, "/tree"); }
  std::string Out() const { return absl::StrCat(directory_, "/out"); }

  // The tree's /bin/sh, which is copy_file, copies `from` to Out().
  absl::StatusOr<ProgramRun> Copy(std::string_view tree,
                                  std::string_view from) {
    std::string program = environment_["DEBIAN_ROOT"];
    std::vector<std::string> argv = {program, std::string(tree), "/bin/sh",
                                     std::string(from), Out()};
    return RunProgram(program, argv, Capture::kOutput);
  }

 private:
  absl::flat_hash_map<std::string, std::string> environment_;
  std::string directory_;
};

TEST_F(DebianRootTest, TheTreeIsWhereTheMachinesProgramsWere) {
  for (std::string_view name : {"bin", "sbin", "lib", "lib64"}) {
    for (std::string_view parent : {"/", "/usr/"}) {
      ASSERT_OK_AND_ASSIGN(ProgramRun run,
                           Copy(Tree(), absl::StrCat(parent, name, "/which")));
      EXPECT_EQ(run.wait_status, 0) << run.output;
      EXPECT_THAT(ReadFileToString(Out()), IsOkAndHolds(name));
    }
  }
}

TEST_F(DebianRootTest, NothingOfTheMachineIsLeftThere) {
  // The machine has them, or the test shows nothing.
  for (std::string_view path : {"/etc/passwd", "/bin/bash", "/usr/bin/env"}) {
    ASSERT_THAT(ReadFileToString(path), IsOk());
    ASSERT_OK_AND_ASSIGN(ProgramRun run, Copy(Tree(), path));
    EXPECT_EQ(WEXITSTATUS(run.wait_status), 1);
    EXPECT_THAT(run.output, HasSubstr(path));
  }
}

// Whatever links the machine has in its root directory.
TEST_F(DebianRootTest, TheRestOfTheMachineIsWhereItWas) {
  ASSERT_OK_AND_ASSIGN(ProgramRun run, Copy(Tree(), "/proc/self/mountinfo"));
  EXPECT_EQ(run.wait_status, 0) << run.output;
  std::string file = absl::StrCat(Tree(), "/usr/bin/which");
  ASSERT_OK_AND_ASSIGN(file, syscalls::realpath(file));
  ASSERT_OK_AND_ASSIGN(run, Copy(Tree(), file));
  EXPECT_EQ(run.wait_status, 0) << run.output;
  EXPECT_THAT(ReadFileToString(Out()), IsOkAndHolds("bin"));
}

// Bazel's sandbox gives the tree by a path from the directory of the action.
TEST_F(DebianRootTest, TakesARelativeTree) {
  std::string program;
  absl::flat_hash_map<std::string, std::string> environment;
  ASSERT_OK_AND_ASSIGN(environment, ReadEnvironment());
  ASSERT_OK_AND_ASSIGN(program, syscalls::realpath(environment["DEBIAN_ROOT"]));
  std::vector<std::string> argv = {program, "tree", "/bin/sh", "/usr/bin/which",
                                   "out"};
  std::string directory = absl::StrCat(Tree(), "/..");
  ASSERT_OK_AND_ASSIGN(
      ProgramRun run,
      RunProgram(program, argv, Capture::kOutput, {.directory = directory}));
  EXPECT_EQ(run.wait_status, 0) << run.output;
  EXPECT_THAT(ReadFileToString(Out()), IsOkAndHolds("bin"));
}

TEST_F(DebianRootTest, RunsNothingWithoutATree) {
  constexpr int kNotStarted = 127;
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       Copy(absl::StrCat(Tree(), "/missing"), "/bin/which"));
  EXPECT_EQ(WEXITSTATUS(run.wait_status), kNotStarted);
  EXPECT_THAT(run.output, HasSubstr("missing"));
}

TEST_F(DebianRootTest, RunsNothingInATreeThatLacksADirectory) {
  constexpr int kNotStarted = 127;
  std::string partial = absl::StrCat(Tree(), "/partial");
  ASSERT_THAT(MakeDirectory(partial), IsOk());
  ASSERT_THAT(MakeDirectory(absl::StrCat(partial, "/usr")), IsOk());
  ASSERT_OK_AND_ASSIGN(ProgramRun run, Copy(partial, "/bin/which"));
  EXPECT_EQ(WEXITSTATUS(run.wait_status), kNotStarted);
  EXPECT_THAT(run.output, HasSubstr("/bin"));
}

}  // namespace
}  // namespace bedrock
