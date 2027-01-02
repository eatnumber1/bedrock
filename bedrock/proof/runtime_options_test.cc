// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The copy of crux-llvm that takes a limit of its heap, and a run that comes to
// its limit. No proof, and none tried: what they rest on is a program of
// others' and the runtime of GHC.
#include "bedrock/proof/runtime_options.h"

#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WEXITSTATUS here

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/proof/verdict.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::Ne;
using ::testing::Not;

struct Ended {
  int code = 0;
  std::string output;
};

// `program` of crux-llvm's release, started as crux.bzl starts it, asked for
// its version with a limit of its heap.
absl::StatusOr<Ended> VersionWithALimit(const std::string &program) {
  std::string loader = TestArgument("loader");
  std::string libraries = loader.substr(0, loader.rfind('/'));
  ASSIGN_OR_RETURN(
      ProgramRun run,
      RunProgram(loader,
                 {loader, "--inhibit-cache", "--library-path", libraries,
                  program, "--version", "+RTS", "-M1g", "-RTS"},
                 Capture::kOutput));
  return Ended{.code = WEXITSTATUS(run.wait_status),
               .output = std::move(run.output)};
}

TEST(RuntimeOptionsTest, TheCopyDiffersInTheOneNumber) {
  ASSERT_OK_AND_ASSIGN(std::string release,
                       ReadFileToString(TestArgument("release")));
  ASSERT_OK_AND_ASSIGN(std::string copy,
                       ReadFileToString(TestArgument("copy")));
  ASSERT_EQ(release.size(), copy.size());
  std::vector<size_t> places;
  for (size_t i = 0; i < release.size(); ++i) {
    if (release[i] != copy[i]) places.push_back(i);
  }
  ASSERT_EQ(places.size(), 1U);
  constexpr char kAllOptions = 4;
  EXPECT_EQ(release[places.front()], kAllOptions - 1);
  EXPECT_EQ(copy[places.front()], kAllOptions);
}

// When the release takes the option, the copy is of no use: delete it.
TEST(RuntimeOptionsTest, TheReleaseStillRefusesALimit) {
  EXPECT_THAT(
      VersionWithALimit(TestArgument("release")),
      absl_testing::IsOkAndHolds(
          AllOf(Field(&Ended::code, Ne(0)),
                Field(&Ended::output, HasSubstr("RTS options are disabled")))));
  EXPECT_THAT(VersionWithALimit(TestArgument("copy")),
              absl_testing::IsOkAndHolds(AllOf(
                  Field(&Ended::code, 0),
                  Field(&Ended::output, HasSubstr("crux-llvm version:")))));
}

TEST(RuntimeOptionsTest, AProgramOfAnotherShapeIsRefused) {
  ASSERT_OK_AND_ASSIGN(std::string release,
                       ReadFileToString(TestArgument("release")));
  ASSERT_OK_AND_ASSIGN(std::string copy, WithEveryRuntimeOption(release));
  // It has no such place any more.
  EXPECT_THAT(WithEveryRuntimeOption(copy),
              StatusIs(absl::StatusCode::kInvalidArgument));
  // And this has it twice.
  EXPECT_THAT(
      WithEveryRuntimeOption(absl::StrCat(release, release)),
      StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("not one place")));
}

// The module of a proof that holds, run with less heap than it needs.
TEST(HeapLimitTest, ARunThatComesToItIsNoProofAndNoFind) {
  ASSERT_OK_AND_ASSIGN(std::string text,
                       ReadFileToString(TestArgument("over_its_limit")));
  for (std::string_view mode : {"valid", "merged", "empty", "found"}) {
    Verdict verdict = Judge(mode, text, "");
    EXPECT_FALSE(verdict.green) << mode;
    EXPECT_THAT(verdict.report, HasSubstr("came to its heap limit")) << mode;
  }
  Verdict ends = JudgeEnds("valid", text, std::vector<std::string_view>{"end"});
  EXPECT_FALSE(ends.green);
  EXPECT_THAT(ends.report, HasSubstr("came to its heap limit"));
}

}  // namespace
}  // namespace bedrock
