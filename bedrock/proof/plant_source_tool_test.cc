// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include <string>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::HasSubstr;

// No proof: tried modeling the build in Crux, which cannot start the tool
// and observe its real file output and exit code.
TEST(PlantSourceToolTest, ReplacesAllAndRefusesMissingText) {
  std::string program = "bedrock/proof/plant_source_tool";
  std::string source = absl::StrCat(testing::TempDir(), "/source.cc");
  std::string output = absl::StrCat(testing::TempDir(), "/planted.cc");
  ASSERT_THAT(WriteStringToFile(source, "old\r\nold\n"), IsOk());
  std::vector<std::string> args = {program, "//proof:example", source, output,
                                   "old", "new"};
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunProgram(program, args, Capture::kOutput));
  ASSERT_EQ(run.wait_status, 0) << run.output;
  EXPECT_THAT(ReadFileToString(output), IsOkAndHolds("new\r\nnew\n"));

  args.insert(args.end(), {"new", "other"});
  ASSERT_OK_AND_ASSIGN(run, RunProgram(program, args, Capture::kOutput));
  EXPECT_NE(run.wait_status, 0);
  EXPECT_THAT(run.output,
              HasSubstr("//proof:example: plant text not found: \"new\""));

  ASSERT_THAT(WriteStringToFile(source, "abc"), IsOk());
  args = {program, "//proof:example", source, output, "ab", "x", "bc", "y"};
  ASSERT_OK_AND_ASSIGN(run, RunProgram(program, args, Capture::kOutput));
  EXPECT_NE(run.wait_status, 0);
  EXPECT_THAT(run.output,
              HasSubstr("//proof:example: plant text not found: \"bc\""));

  args.pop_back();
  ASSERT_OK_AND_ASSIGN(run, RunProgram(program, args, Capture::kOutput));
  EXPECT_NE(run.wait_status, 0);
  EXPECT_THAT(run.output, HasSubstr("usage: plant_source_tool"));

  ASSERT_OK_AND_ASSIGN(
      run, RunProgram(program, std::vector<std::string>{program},
                      Capture::kOutput));
  EXPECT_NE(run.wait_status, 0);
  EXPECT_THAT(run.output, HasSubstr("usage: plant_source_tool"));

  args = {program, "//proof:example", source + ".missing", output};
  ASSERT_OK_AND_ASSIGN(run, RunProgram(program, args, Capture::kOutput));
  EXPECT_NE(run.wait_status, 0);
  EXPECT_THAT(run.output, HasSubstr("NOT_FOUND"));
}

}  // namespace
}  // namespace bedrock
