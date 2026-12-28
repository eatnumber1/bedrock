// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A proof that runs with one planted mistake on (planted_proof_main.cc). No
// proof was tried: it is about what other programs print, crux-llvm with them.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/environment.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::AllOf;
using ::testing::HasSubstr;
using ::testing::Not;

// What the proof of at_most_nine.cc writes with these variables.
std::string Written(std::vector<std::pair<std::string, std::string>> with) {
  auto environment = ReadEnvironment();
  if (!environment.ok()) return environment.status().ToString();
  std::string program = (*environment)["PROOF_PROGRAM"];
  std::vector<std::string> arguments = {program};
  for (std::string_view each : absl::StrSplit((*environment)["PROOF"], ' ')) {
    arguments.emplace_back(each);
  }
  with.emplace_back("TEST_TMPDIR", testing::TempDir());
  absl::StatusOr<ProgramRun> run = RunProgram(
      program, arguments, Capture::kOutput, {.environment = std::move(with)});
  return run.ok() ? run->output : run.status().ToString();
}

TEST(PlantedProofTest, AProofSeesTheOneMistakeThatIsOn) {
  EXPECT_THAT(Written({{"PLANTED_LIST", "1"}}),
              HasSubstr("\nProof.at_most_nine_proof_test has the mistakes: "
                        "1 2 3 4 5 6 7\n"));
  const std::string holds = "[       OK ] Proof.at_most_nine_proof_test (0 ms)";
  EXPECT_THAT(Written({}), AllOf(HasSubstr("proved 1"), HasSubstr(holds)));
  auto written_by_run = [](std::string number) {
    return Written({{"TEST_RUN_NUMBER", std::move(number)}});
  };
  // The first has every value come back as it is, the second has none.
  EXPECT_THAT(written_by_run("1"),
              HasSubstr("[  FAILED  ] Proof.at_most_nine_proof_test (0 ms)"));
  EXPECT_THAT(written_by_run("2"),
              AllOf(HasSubstr("proved 1"), HasSubstr(holds)));
  // The proof has no such mistake, so that it need not run.
  EXPECT_THAT(written_by_run("8"),
              AllOf(Not(HasSubstr("proved")), HasSubstr(holds)));
  EXPECT_THAT(Written({{"TEST_RUN_NUMBER", "x"}}), HasSubstr("'x'"));
}

}  // namespace
}  // namespace bedrock
