// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof tried: it is clang that counts, and a proof runs its bitcode without
// the calls that it adds.
#include "bedrock/testonly/work_count.h"

#include <cstdint>
#include <future>

#include "absl/base/attributes.h"
#include "absl/status/status_matchers.h"
#include "bedrock/environment.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::testing::AllOf;
using ::testing::Eq;
using ::testing::Ge;
using ::testing::HasSubstr;
using ::testing::Le;
using ::testing::Lt;

// Some work that the compiler can't do itself.
ABSL_ATTRIBUTE_NOINLINE void Work(uint64_t rounds) {
  volatile uint64_t sum = 0;
  for (uint64_t i = 0; i < rounds; ++i) sum = sum + i;
}

uint64_t BlocksOf(uint64_t rounds) {
  uint64_t before = BlocksRun();
  Work(rounds);
  return BlocksRun() - before;
}

// chosen: a loop is one or two blocks in each round, or a part of one if clang
// makes several rounds of it into one.
constexpr uint64_t kRounds = 1000;
constexpr uint64_t kFewest = kRounds / 16;
constexpr uint64_t kMost = kRounds * 3;

TEST(WorkCountTest, TheSameWorkIsTheSameNumber) {
  uint64_t blocks = BlocksOf(kRounds);
  EXPECT_THAT(blocks, AllOf(Ge(kFewest), Le(kMost)));
  EXPECT_THAT(BlocksOf(kRounds), Eq(blocks));
  EXPECT_THAT(BlocksOf(2 * kRounds), Ge(blocks + kFewest));
}

// The work of a thread that waits for another's.
uint64_t BlocksBesideAnother() {
  uint64_t before = BlocksRun();
  std::async(std::launch::async, &Work, kRounds).get();
  return BlocksRun() - before;
}

TEST(WorkCountTest, AnotherThreadsWorkDoesNotCount) {
  EXPECT_THAT(BlocksBesideAnother(), Lt(kFewest));
}

// What BUILD.bazel gives a cc_test, it has.
TEST(WorkCountTest, TheTestHasItsArgumentsDataAndEnvironment) {
  EXPECT_TRUE(GTEST_FLAG_GET(also_run_disabled_tests));
  ASSERT_OK_AND_ASSIGN(auto environment, ReadEnvironment());
  EXPECT_THAT(ReadFileToString(environment["ITS_DATA"]),
              IsOkAndHolds(HasSubstr("BlocksRun")));
}

}  // namespace
}  // namespace bedrock
