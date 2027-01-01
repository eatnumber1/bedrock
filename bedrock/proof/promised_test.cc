// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, none tried: it is of what a proof's check refuses, and gtest's run
// of the same check shows it. //bedrock:poll_timeout_promises_test has the runs of crux.
#include "bedrock/proof/promised.h"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/functional/function_ref.h"
#include "absl/status/statusor.h"
#include "bedrock/promise.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/status.h"
#include "gmock/gmock.h"
#include "gtest/gtest-spi.h"
#include "gtest/gtest.h"

namespace bedrock {

namespace {
absl::StatusOr<int> FailsWithErrno() { return ErrnoToStatus(EIO, "to read"); }
int NumberOf(const absl::StatusOr<int> &value) {
  return value.ok() ? *value : 0;
}
}  // namespace

// crux's: here a stand-in may give any answer.
void CrucibleAssume(uint8_t /*condition*/, const void *absl_nonnull /*file*/,
                    int /*line*/) {}

template <>
struct Promise<&FailsWithErrno> {
  static bool Allows(const absl::StatusOr<int> &answer) { return !answer.ok(); }
};

template <>
struct Promise<&NumberOf> {
  static bool Allows(const absl::StatusOr<int> &value, int answer) {
    return answer == (value.ok() ? *value : 0);
  }
};

namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

// The messages of the checks that fail in `run`.
std::vector<std::string> FailuresOf(absl::FunctionRef<void()> run) {
  testing::TestPartResultArray failures;
  {
    testing::ScopedFakeTestPartResultReporter reporter(
        testing::ScopedFakeTestPartResultReporter::
            INTERCEPT_ONLY_CURRENT_THREAD,
        &failures);
    run();
  }
  std::vector<std::string> messages;
  messages.reserve(static_cast<size_t>(failures.size()));
  for (int i = 0; i < failures.size(); ++i) {
    messages.emplace_back(failures.GetTestPartResult(i).message());
  }
  return messages;
}

void ExpectKept() {
  bool is_kept = Promised<&FailsWithErrno>::Keeps();
  EXPECT_TRUE(is_kept);
}

// Its callers' proofs would hold without that answer.
TEST(PromisedTest, AnAnswerThatNoStandInGivesIsRefused) {
  EXPECT_THAT(FailuresOf(ExpectKept),
              ElementsAre(HasSubstr("is_one_of_the_stand_in")));
}

// The function has no proof of that argument for the caller to rest on.
TEST(PromisedTest, AnArgumentThatNoProofIsOfIsRefused) {
  EXPECT_THAT(FailuresOf([] { Promised<&NumberOf>::StandIn(7); }), IsEmpty());
  EXPECT_THAT(FailuresOf([] {
                Promised<&NumberOf>::StandIn(ErrnoToStatus(EIO, "to read"));
              }),
              ElementsAre(HasSubstr("are_arguments_of_the_proof")));
}

}  // namespace

// Promised refuses the first when it is compiled.
static_assert(CanChange<int &>);
static_assert(!CanChange<const int &> && !CanChange<int> && !CanChange<int &&>);

// Compiled alone, so that //tools/redundant_tests sees which mistakes in it do
// not compile for an absl::StatusOr.
template struct StandInFor<&FailsWithErrno>;

}  // namespace bedrock
