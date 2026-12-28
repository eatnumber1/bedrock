// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The switches of a program that is built with them. No proof was tried: they
// read what the kernel says of a process.
#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WEXITSTATUS here

#include <string>
#include <utility>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "bedrock/subprocess.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

// How the probe ends with these variables.
int EndOfTheProbe(
    std::vector<std::pair<std::string, std::string>> environment) {
  std::string program = "test/own_mistakes/planted_probe";
  std::vector<std::string> arguments = {program};
  absl::StatusOr<ProgramRun> run =
      RunProgram(program, arguments, Capture::kOutput,
                 {.environment = std::move(environment)});
  EXPECT_THAT(run, ::absl_testing::IsOk());
  return run.ok() ? WEXITSTATUS(run->wait_status) : -1;
}

TEST(PlantedProbeTest, TheNumberOfTheRunTurnsAMistakeOnButInTheHostOfAGuest) {
  EXPECT_EQ(EndOfTheProbe({{"TEST_RUN_NUMBER", "1"}}), 0);
  EXPECT_EQ(EndOfTheProbe({{"TEST_RUN_NUMBER", "2"}}), 8);
  EXPECT_EQ(EndOfTheProbe({{"TEST_RUN_NUMBER", "3"}}), 7);
  std::vector<std::pair<std::string, std::string>> environment = {
      {"TEST_RUN_NUMBER", "2"},
      {"TEST_TARGET", "//a:b"},
      {"PLANTED_GUESTS", ",//a:a,//a:b,"}};
  EXPECT_EQ(EndOfTheProbe(environment), 7);
  // Another test has no guest.
  environment[1].second = "//a";
  EXPECT_EQ(EndOfTheProbe(environment), 8);
}

TEST(PlantedProbeTest, TheListSaysWhichMistakeEachRunHas) {
  auto end_of_run = [](std::string number) {
    return EndOfTheProbe(
        {{"TEST_RUN_NUMBER", std::move(number)}, {"PLANTED_NUMBERS", ",2,1,"}});
  };
  EXPECT_EQ(end_of_run("1"), 8);
  EXPECT_EQ(end_of_run("2"), 0);
  EXPECT_EQ(end_of_run("3"), 7);
  EXPECT_EQ(end_of_run("4"), 7);
}

}  // namespace
}  // namespace bedrock
