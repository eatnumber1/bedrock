// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the texts are examples of what the plugin writes.
#include "tools/shared_state/facts.h"

#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;

TEST(AddFactsTest, HasThoseOfAllFiles) {
  FactLines facts;
  EXPECT_THAT(AddFacts("a.cc", "calls\tmain\tf\nend\t1\n", facts), IsOk());
  EXPECT_THAT(AddFacts("b.cc", "calls\tf\tg\ncalls\tmain\tf\nend\t2\n", facts),
              IsOk());
  EXPECT_THAT(facts, ElementsAre("calls\tf\tg", "calls\tmain\tf"));
}

class IncompleteFactsTest : public testing::TestWithParam<std::string_view> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(IncompleteFactsTest, Refused) {
  FactLines facts;
  EXPECT_THAT(AddFacts("a.cc", GetParam(), facts),
              StatusIs(absl::StatusCode::kFailedPrecondition,
                       HasSubstr("a.cc does not have all of its facts")));
}

// Nothing, no end, an end cut short, and a fact that is missing.
// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(Each, IncompleteFactsTest,
                         testing::Values("", "calls\tmain\tf\n",
                                         "calls\tmain\tf\nend\t",
                                         "calls\tmain\tf\nend\t2\n"));

}  // namespace
}  // namespace bedrock
