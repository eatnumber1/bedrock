// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The switches of a program that is built with them. No proof was tried: they
// read what the kernel says of a process.
#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WEXITSTATUS here

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using Variables = absl::btree_map<std::string, std::string>;

// Runs a program of this package with these variables too. Those of this test
// are not to name the mistake, as own_mistakes may run it.
absl::StatusOr<ProgramRun> RunProbe(std::vector<std::string> command,
                                    Variables variables) {
  for (std::string &word : command) {
    word = absl::StrCat("test/own_mistakes/", word);
  }
  variables.insert({"PLANTED_NUMBERS", ""});
  std::vector<std::pair<std::string, std::string>> environment(
      variables.begin(), variables.end());
  return RunProgram(command[0], command, Capture::kOutput,
                    {.environment = std::move(environment)});
}

// How the probe ends with these variables.
int EndOfTheProbe(Variables variables) {
  absl::StatusOr<ProgramRun> run =
      RunProbe({"planted_probe"}, std::move(variables));
  EXPECT_THAT(run, ::absl_testing::IsOk());
  return run.ok() ? WEXITSTATUS(run->wait_status) : -1;
}

TEST(PlantedProbeTest, TheNumberOfTheRunTurnsAMistakeOnInNoHost) {
  EXPECT_EQ(EndOfTheProbe({{"TEST_RUN_NUMBER", "1"}}), 0);
  EXPECT_EQ(EndOfTheProbe({{"TEST_RUN_NUMBER", "2"}}), 8);
  EXPECT_EQ(EndOfTheProbe({{"TEST_RUN_NUMBER", "3"}}), 7);
  Variables environment = {{"TEST_RUN_NUMBER", "2"},
                           {"TEST_TARGET", "//a:b"},
                           {"PLANTED_GUESTS", ",//a:a,//a:b,"}};
  EXPECT_EQ(EndOfTheProbe(environment), 7);
  // Another test has no guest.
  environment["TEST_TARGET"] = "//a";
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

// The number of no mistake.
const Variables &NoMistake() {
  static const absl::NoDestructor<Variables> kVariables(
      Variables{{"TEST_RUN_NUMBER", "99"}});
  return *kVariables;
}

// What it prints before it is ended.
std::string OutputOfHungryProbe(std::string_view limit,
                                const Variables &variables) {
  absl::StatusOr<ProgramRun> run =
      RunProbe({absl::StrCat("hungry_probe_", limit)}, variables);
  EXPECT_THAT(run, ::absl_testing::IsOk());
  if (!run.ok()) return run.status().ToString();
  EXPECT_EQ(WEXITSTATUS(run->wait_status), 1);
  return run->output;
}

TEST(PlantedProbeTest, OneThatWorksForLongMayNotFillTheKernelsMemory) {
  EXPECT_EQ(OutputOfHungryProbe("with_little", NoMistake()), "");
  // What a run fails by with each mistake, it is to fail by without one too.
  Variables last_of_list = {{"TEST_RUN_NUMBER", "2"},
                            {"PLANTED_NUMBERS", ",1,"}};
  EXPECT_EQ(OutputOfHungryProbe("with_little", last_of_list), "");
  // Until its time is up.
  EXPECT_EQ(OutputOfHungryProbe("with_much", NoMistake()), "goes on\n");
  // Nor may it fill the host's: the limit of a guest's test is not the
  // limit here (planted_threads_test).
  absl::StatusOr<ProgramRun> threads =
      RunProbe({"planted_threads_probe"}, NoMistake());
  ASSERT_THAT(threads, ::absl_testing::IsOk());
  EXPECT_EQ(WEXITSTATUS(threads->wait_status), 1);
  EXPECT_THAT(threads->output, ::testing::HasSubstr("pthread_create("));
}

TEST(PlantedProbeTest, AProgramThatItStartsMayWorkForASecond) {
  absl::StatusOr<ProgramRun> run =
      RunProbe({"planted_starting_probe", "busy_probe"}, NoMistake());
  ASSERT_THAT(run, ::absl_testing::IsOk());
  EXPECT_EQ(run->wait_status, 0);
}

}  // namespace
}  // namespace bedrock
