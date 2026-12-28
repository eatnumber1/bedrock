// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// linux_prepared_tree_run compiles for the architecture it is told. No proof:
// kbuild writes the log, and bedrock/proof does not run it.
#include <string>

#include "bedrock/environment.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace {

using ::testing::ContainsRegex;

TEST(Arm64Test, FuseIsCompiledForArm64) {
  ASSERT_OK_AND_ASSIGN(auto environment, bedrock::ReadEnvironment());
  ASSERT_OK_AND_ASSIGN(std::string log,
                       bedrock::ReadFileToString(environment["COMPILE_LOG"]));
  EXPECT_THAT(log, ContainsRegex("--target=aarch64-linux-gnu.*dev_uring[.]o"));
}

}  // namespace
