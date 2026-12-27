// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// cost_exec (cost_report.cc), over a directory in place of the cgroup: a
// command that was not in the cgroup would cost nothing and pass every budget.
// Environment, from BUILD.bazel: COST_REPORT.
// WIFEXITED and its like: include-cleaner attributes them to this C header.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros are defined here.
#include <stdlib.h>

#include <string>
#include <utility>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/test_environment_value.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::testing::HasSubstr;
using ::testing::Not;

class CostExecTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(cgroup_, MakeTempDirectory(testing::TempDir(), "cg"));
    ASSERT_OK_AND_ASSIGN(
        program_, syscalls::realpath(TestEnvironmentValue("COST_REPORT")));
  }

  // `cost_exec sh -c SCRIPT sh ARGS...`.
  absl::StatusOr<ProgramRun> CostExec(const std::string &script,
                                      const std::vector<std::string> &args) {
    std::vector<std::string> argv = {"cost_exec", "sh", "-c", script, "sh"};
    argv.insert(argv.end(), args.begin(), args.end());
    std::vector<std::pair<std::string, std::string>> environment = {
        {"COST_CGROUP", cgroup_}};
    return RunProgram(program_, argv, Capture::kOutput,
                      {.environment = environment});
  }

  std::string cgroup_;
  std::string program_;
};

// The pid in the cgroup is the command's own, so its caller's pid for it is
// the daemon's.
TEST_F(CostExecTest, JoinsTheCgroupAndBecomesTheCommand) {
  std::string procs = absl::StrCat(cgroup_, "/cgroup.procs");
  ASSERT_THAT(WriteStringToFile(procs, ""), IsOk());
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       CostExec(R"(echo "$$"; echo "$1,$2" >&2; exit 3)",
                                {"an arg", "two words"}));
  ASSERT_TRUE(WIFEXITED(run.wait_status));
  EXPECT_EQ(WEXITSTATUS(run.wait_status), 3);
  ASSERT_OK_AND_ASSIGN(std::string pid, ReadFileToString(procs));
  EXPECT_EQ(run.output, absl::StrCat(pid, "an arg,two words\n"));
}

TEST_F(CostExecTest, RunsNothingWithoutACgroupToJoin) {
  ASSERT_OK_AND_ASSIGN(ProgramRun run, CostExec("echo ran", {}));
  ASSERT_TRUE(WIFEXITED(run.wait_status));
  EXPECT_NE(WEXITSTATUS(run.wait_status), 0);
  EXPECT_THAT(run.output, HasSubstr("cgroup.procs"));
  EXPECT_THAT(run.output, Not(HasSubstr("ran\n")));
}

}  // namespace
}  // namespace dcfs
