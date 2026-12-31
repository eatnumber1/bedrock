// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The environment of checks_nothing_environment.cc leaves a program nothing to
// check: the Weakens check counts on it (weakens/weakens_vacuous.h).
// No proof, and none tried: it is gtest's own behaviour, seen by running it.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::AllOf;
using ::testing::HasSubstr;
using ::testing::Not;

// Runs the program that the argument `--NAME=PATH` names, apart from what
// Bazel tells this test about its own report.
ProgramRun RunProbe(std::string_view name) {
  std::vector<std::string> argv = {std::string(name)};
  std::vector<std::pair<std::string, std::string>> environment = {
      {"TEST_PREMATURE_EXIT_FILE", ""},
      {"XML_OUTPUT_FILE", ""},
      {"GTEST_OUTPUT", ""},
  };
  absl::StatusOr<ProgramRun> run =
      RunProgram(TestArgumentPath(name), argv, Capture::kOutput,
                 {.environment = environment});
  if (!run.ok()) {
    ADD_FAILURE() << "cannot run " << name << ": " << run.status();
    return {};
  }
  return *std::move(run);
}

// The second run is the control: without the library the program does run its
// suite and its case, and the case fails.
TEST(ChecksNothing, NoSuiteAndNoCaseRunsBesideIt) {
  ProgramRun run = RunProbe("skipped");
  ProgramRun control = RunProbe("control");

  EXPECT_EQ(run.wait_status, 0) << run.output;
  EXPECT_THAT(
      run.output,
      AllOf(HasSubstr("checks nothing under ThreadSanitizer"),
            Not(HasSubstr("the suite ran")), Not(HasSubstr("the case ran"))));
  EXPECT_NE(control.wait_status, 0) << control.output;
  EXPECT_THAT(control.output,
              AllOf(HasSubstr("the suite ran"), HasSubstr("the case ran")));
}

}  // namespace
}  // namespace bedrock
