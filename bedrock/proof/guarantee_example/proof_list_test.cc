// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What proof_list() and proof_list_here() (proof_list.bzl) find.
//
// No proof: it compares two files of the build with what they have to be. None
// tried.
#include "absl/status/status_matchers.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;

// Each function of `nearer`, and crux's proof of its guarantees. That proof
// takes the first value of `calls_counted`.
TEST(ProofListTest, HasEachFunctionOfALibrary) {
  EXPECT_THAT(
      ReadFileToString(TestArgument("list")),
      IsOkAndHolds(
          "assumes bedrock::Counted(int)\n  its proof assumes 1\n"
          "assumes bedrock::Nearer(int)\n  its proof assumes 1\n"
          "guarantee bedrock::Guarantee<&bedrock::Counted>::Allows(int, int)\n"
          "guarantee bedrock::Guarantee<&bedrock::Nearer>::Allows(int, int)\n"
          "owed bedrock::Unproved(int)\n  no proven guarantee\n"));
}

// None is passed over without a word: one that only a sanitizer's build has is
// read through its shadow, and has no target here without one.
TEST(ProofListTest, IsOfEachLibraryThatIsNotForTests) {
  EXPECT_THAT(ReadFileToString(TestArgument("libraries")),
              IsOkAndHolds("{\"headers_alone\":\"headers_alone\","
                           "\"no_guarantee\":\"no_guarantee\","
                           "\"only_in_tsan\":\"only_in_tsan_style_shadow\","
                           "\"unread\":null}\n"));
}

}  // namespace
}  // namespace bedrock
