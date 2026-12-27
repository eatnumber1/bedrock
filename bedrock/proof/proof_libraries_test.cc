// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a build of `//...` and a run of the tests take from the proofs: no
// native code of a library that only a proof's `bitcode` reads, as nothing
// reads it, no verdict that looks quick though its proof takes minutes, and no
// clang-tidy over a copy of a source with a defect planted in it. The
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

// Such a copy differs from its source, which clang-tidy reads, by the planted
// defect alone.
TEST(ProofLibrariesTest, ClangTidyReadsNoPlantedSource) {
  ASSERT_OK_AND_ASSIGN(std::string planted, Listed("PLANTED_SOURCES"));
  ASSERT_OK_AND_ASSIGN(std::string targets, Listed("TARGETS_READ"));
  ASSERT_OK_AND_ASSIGN(std::string read, Listed("PLANTED_SOURCES_READ"));
  EXPECT_THAT(planted, Not(IsEmpty())) << "the query finds no planted source";
  EXPECT_THAT(targets, Not(IsEmpty())) << "the query finds no target";
  EXPECT_THAT(read, IsEmpty())
      << "copies that clang-tidy reads; fix: style_findings_here "
         "(tools/style_checks.bzl) has to leave out the target of each";
}

}  // namespace
}  // namespace bedrock
