// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/third_party_readmes.h"

#include <vector>

#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "gmock/gmock.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::ElementsAre;
using ::testing::SizeIs;
using ::testing::StartsWith;

TEST(ThirdPartyReadmes, RefusesADirectoryWithoutOne) {
  std::vector<TreeRefusal> refusals =
      ThirdPartyReadmes(SourceTree({{"third_party/BUILD.bazel", ""},
                                    {"third_party/a/BUILD.bazel", ""},
                                    {"third_party/a/README.md", ""},
                                    {"third_party/b/sub/README.md", ""},
                                    {"third_party/b/z", ""}}));
  ASSERT_THAT(refusals, SizeIs(1));
  EXPECT_EQ(refusals[0].path, "third_party/b/sub/README.md");
  EXPECT_THAT(
      TextsOfRealRules({refusals[0].refusal}),
      ElementsAre(StartsWith("third_party/b/sub/README.md: is in "
                             "third_party/b/, which has no README.md")));
}

}  // namespace
}  // namespace groundrules
