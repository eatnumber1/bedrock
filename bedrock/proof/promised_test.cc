// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, none tried: it is of what a proof's check refuses, and gtest's run
// of the same check shows it. poll_proof has the runs of crux.
#include "bedrock/proof/promised.h"

#include <cerrno>

#include "absl/status/statusor.h"
#include "bedrock/promise.h"
#include "bedrock/status.h"
#include "gmock/gmock.h"
#include "gtest/gtest-spi.h"
#include "gtest/gtest.h"

namespace bedrock {

namespace {
absl::StatusOr<int> FailsWithErrno() { return ErrnoToStatus(EIO, "to read"); }
}  // namespace

template <>
struct Promise<&FailsWithErrno> {
  static bool Allows(const absl::StatusOr<int> &answer) { return !answer.ok(); }
};

namespace {

// Its callers' proofs would hold without that answer.
TEST(PromisedTest, AnAnswerThatNoStandInGivesIsRefused) {
  testing::TestPartResultArray failures;
  {
    testing::ScopedFakeTestPartResultReporter reporter(
        testing::ScopedFakeTestPartResultReporter::
            INTERCEPT_ONLY_CURRENT_THREAD,
        &failures);
    EXPECT_TRUE(Promised<&FailsWithErrno>::Keeps());
  }
  ASSERT_EQ(failures.size(), 1);
  EXPECT_THAT(failures.GetTestPartResult(0).message(),
              testing::HasSubstr("is_one_of_the_stand_in"));
}

}  // namespace

// Compiled alone, so that //tools/own_mistakes sees which mistakes in it do not
// compile for an absl::StatusOr.
template struct StandInFor<&FailsWithErrno>;

}  // namespace bedrock
