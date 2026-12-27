// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a build of `//...` and a run of the tests take from the proofs: no
// native code of a library that only a proof's `bitcode` reads, as nothing
// reads it, and no verdict that looks quick though its proof takes minutes. The
// genqueries of BUILD.bazel list the targets.
#include <string>
#include <string_view>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "bedrock/environment.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::IsEmpty;
using ::testing::Not;

// The targets of the genquery whose output is the file that `variable` names.
absl::StatusOr<std::string> Listed(std::string_view variable) {
  ASSIGN_OR_RETURN(auto environment, ReadEnvironment());
  return ReadFileToString(environment[variable]);
}

TEST(ProofLibrariesTest, NoneIsBuiltNatively) {
  ASSERT_OK_AND_ASSIGN(std::string libraries, Listed("PROOF_LIBRARIES"));
  ASSERT_OK_AND_ASSIGN(std::string native, Listed("BUILT_NATIVELY"));
  EXPECT_THAT(libraries, Not(IsEmpty())) << "the query finds no library";
  EXPECT_THAT(native, IsEmpty())
      << "libraries that a `bitcode` reads and `//...` builds; fix: give each "
         "`tags = NOT_BUILT_NATIVELY` (bitcode.bzl)";
}

TEST(ProofLibrariesTest, EachVerdictHasTheTagOfASlowBuild) {
  ASSERT_OK_AND_ASSIGN(std::string verdicts, Listed("VERDICTS"));
  ASSERT_OK_AND_ASSIGN(std::string untagged, Listed("UNTAGGED"));
  EXPECT_THAT(verdicts, Not(IsEmpty())) << "the query finds no verdict";
  EXPECT_THAT(untagged, IsEmpty())
      << "verdicts without the tag `slow-build`; fix: make each with "
         "verdict_test (verdict_test.bzl)";
}

}  // namespace
}  // namespace bedrock
