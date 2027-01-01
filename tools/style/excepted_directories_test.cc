// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/style/excepted_directories.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/style/allowlist.h"

namespace dcfs {
namespace {

using ::testing::ElementsAre;
using ::testing::StartsWith;

// No proof, and none tried: the verifier has no model of RE2 or of Abseil's
// containers, which read and hold the findings.
TEST(ExceptedDirectoriesTest, ALineLeavesOutItsDirectoryForAReason) {
  constexpr std::string_view kList =
      "# The header of the list, then its marker:\n"
      "# shrink-only: lines\n"
      "a/\n"
      "# Nothing runs beside this.\n"
      "b\n"
      "c/\n"
      "# Nothing runs beside this.\n"
      "d/\n"
      "# Nothing runs beside this.\n"
      "e/\n";
  constexpr std::string_view kFound =
      "a/a.cc|F|bedrock-unstable-element|1\n"
      "a/a.cc|F|misc-a|1\n"
      "b/a.cc|F|bedrock-unstable-element|1\n"
      "c/c/a.h|F|bedrock-unstable-element|2\n"
      "d/a.cc|F|misc-a|1\n"
      "e/a.cc|F|bedrock-unstable-element|1\n"
      "ee/a.cc|F|bedrock-unstable-element|1\n"
      "z/e/a.cc|F|bedrock-unstable-element|1\n";
  ASSERT_OK_AND_ASSIGN(Allowlist found, ParseAllowlist(kFound));
  auto at = [](std::string_view rest) {
    return StartsWith(
        absl::StrCat("tools/unstable_element_directories.txt:", rest));
  };
  Judged judged = WithoutExcepted(found, kList, StaleLines::kAll);
  EXPECT_THAT(judged.problems,
              ElementsAre(at("3: a/ has no reason"), at("5: b is no directory"),
                          at("6: c/ has no reason"),
                          at("8: d/ leaves out no finding")));
  std::vector<std::string> left;
  for (const auto &[key, count] : judged.found.counts) {
    left.push_back(AllowlistLine(key, count));
  }
  EXPECT_THAT(
      left,
      ElementsAre("a/a.cc|F|misc-a|1", "b/a.cc|F|bedrock-unstable-element|1",
                  "d/a.cc|F|misc-a|1", "ee/a.cc|F|bedrock-unstable-element|1",
                  "z/e/a.cc|F|bedrock-unstable-element|1"));
  EXPECT_THAT(WithoutExcepted(found, kList, StaleLines::kSourcesOnly).problems,
              ElementsAre(at("3: a/ has no reason"), at("5: b is no directory"),
                          at("6: c/ has no reason")));
}

}  // namespace
}  // namespace dcfs
