// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The program itself, on canned outputs of crux-llvm. No proof, and none tried:
// it reads and writes files. What a proof is, verdict_unit_test.cc says.
#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WEXITSTATUS here

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::AllOf;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::Not;

// What crux-llvm writes of a proof that holds and joins its paths.
constexpr std::string_view kProved =
    "[Crux]   Total: 3\n[Crux]   Proved: 3\n[Crux]   Disproved: 0\n"
    "[Crux]   Incomplete: 0\n[Crux]   Unknown: 0\n"
    "[Crux] Overall status: Valid.\nexit 0\n";

struct Ended {
  int code = 0;
  std::string output;
};

std::string In(std::string_view name) {
  return absl::StrCat(testing::TempDir(), "/", name);
}

absl::StatusOr<Ended> RunMain(const std::vector<std::string> &arguments) {
  std::string program = TestArgument("program");
  std::vector<std::string> argv = {program};
  argv.insert(argv.end(), arguments.begin(), arguments.end());
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(program, argv, Capture::kOutput));
  return Ended{.code = WEXITSTATUS(run.wait_status),
               .output = std::move(run.output)};
}

auto Fails(std::string_view why) {
  return AllOf(Field(&Ended::code, 1), Field(&Ended::output, HasSubstr(why)));
}

// And of one that found a mistake.
constexpr std::string_view kFound =
    "[Crux] Found counterexample for verification goal\n"
    "[Crux]   f.cc:1:1: error: in f\n[Crux]   a == b: \n"
    "[Crux]   crucible_assert\n"
    "[Crux]   Total: 3\n[Crux]   Proved: 2\n[Crux]   Disproved: 1\n"
    "[Crux]   Incomplete: 0\n[Crux]   Unknown: 0\n"
    "[Crux] Overall status: Invalid.\nexit 1\n";

class CruxProvenMainTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_THAT(WriteStringToFile(In("good"), kProved), IsOk());
    ASSERT_THAT(WriteStringToFile(In("bad"), kFound), IsOk());
  }
};

TEST_F(CruxProvenMainTest, WritesWhatIsProvenOrNothing) {
  ASSERT_OK_AND_ASSIGN(
      Ended done,
      RunMain({In("out"), "a", "cpu x", "merged", In("good"), "1", "a == b",
               In("bad"), "b", "cpu y", "merged", In("good"), "2", "a == b",
               In("bad"), "a == b", In("bad")}));
  EXPECT_EQ(done.code, 0) << done.output;
  EXPECT_THAT(ReadFileToString(In("out")),
              IsOkAndHolds("a over cpu x\nb over cpu y\n"));

  // One of two is no shorter list.
  ASSERT_OK_AND_ASSIGN(
      done, RunMain({In("none"), "a", "cpu x", "merged", In("good"), "1",
                     "a == b", In("bad"), "b", "cpu y", "merged", In("bad"),
                     "1", "a == b", In("bad")}));
  EXPECT_THAT(done, Fails("b is not proven: "));
  EXPECT_THAT(ReadFileToString(In("none")), Not(IsOk()));
  // It counts no paths, so it is none of a run that keeps them apart.
  ASSERT_OK_AND_ASSIGN(done, RunMain({In("none"), "a", "cpu x", "valid",
                                      In("good"), "1", "a == b", In("bad")}));
  EXPECT_THAT(done, Fails("a is not proven: "));
  // A mistake that was found is no proof, though its verdict is green.
  ASSERT_OK_AND_ASSIGN(done, RunMain({In("none"), "a", "cpu x", "found",
                                      In("bad"), "1", "a == b", In("bad")}));
  EXPECT_THAT(done, Fails("a: found is not the mode of a proof"));
}

// crux says "Valid" too where it reaches one of the checks and not the rest.
TEST_F(CruxProvenMainTest, AProofWhoseCanaryFindsNothingIsNone) {
  ASSERT_OK_AND_ASSIGN(
      Ended done, RunMain({In("none"), "a", "cpu x", "merged", In("good"), "2",
                           "a == b", In("bad"), "sometimes c", In("good")}));
  EXPECT_THAT(done, Fails("a is not proven: no run finds \"sometimes c\""));
  ASSERT_OK_AND_ASSIGN(
      done, RunMain({In("none"), "a", "cpu x", "merged", In("good"), "0"}));
  EXPECT_THAT(done, Fails("a is not proven: it has no canaries"));
  EXPECT_THAT(ReadFileToString(In("none")), Not(IsOk()));
}

TEST_F(CruxProvenMainTest, RefusesWhatItCannotRead) {
  ASSERT_OK_AND_ASSIGN(Ended done, RunMain({}));
  EXPECT_THAT(done, Fails("no OUT"));
  for (const std::vector<std::string> &rest :
       {std::vector<std::string>{}, std::vector<std::string>{In("good")},
        std::vector<std::string>{In("good"), "one", "a == b", In("bad")},
        std::vector<std::string>{In("good"), "1", "a == b"}}) {
    std::vector<std::string> arguments = {In("none"), "a", "cpu x", "merged"};
    arguments.insert(arguments.end(), rest.begin(), rest.end());
    ASSERT_OK_AND_ASSIGN(done, RunMain(arguments));
    EXPECT_THAT(done, Fails("OUT [PROVES OVER MODE CRUX_OUTPUT N CANARIES]"));
  }
  ASSERT_OK_AND_ASSIGN(
      done, RunMain({In("none"), "a", "cpu x", "merged", In("missing"), "1",
                     "a == b", In("bad")}));
  EXPECT_THAT(done, Fails("missing"));
  ASSERT_OK_AND_ASSIGN(
      done, RunMain({In("none"), "a", "cpu x", "merged", In("good"), "1",
                     "a == b", In("missing")}));
  EXPECT_THAT(done, Fails("missing"));
}

}  // namespace
}  // namespace bedrock
