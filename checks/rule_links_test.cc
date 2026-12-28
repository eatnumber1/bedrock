// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/rule_links.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "gmock/gmock.h"
#include "groundrules/refusal.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::StartsWith;

std::vector<std::string> Links(
    std::string_view body, std::string_view path = "docs/rules/style/a.md") {
  std::string text = absl::StrCat("---\nid: rule-a\n---\n\n", body, "\n");
  std::vector<Refusal> refusals;
  for (TreeRefusal &found : RuleLinks(SourceTree(
           {{std::string(path), text}, {"docs/rules/style/b.md", "b\n"}}))) {
    EXPECT_EQ(found.path, path);
    refusals.push_back(std::move(found.refusal));
  }
  return TextsOfRealRules(refusals);
}

TEST(RuleLinks, TakesALinkToWhatIsThere) {
  EXPECT_THAT(
      Links(R"([b](/docs/rules/style/b.md#x), [b](b.md), [dir](../style),
[web](https://example.com/x), [here](#here)

[ref]: /docs/rules/style/b.md

```text
[code](/gone.md)
[code]: /gone.md
```)"),
      IsEmpty());
}

// No proof, and none tried: what is read is found by regular expressions, and
// crux-llvm has no stand-in for RE2.
TEST(RuleLinks, ReadsAgentsMd) {
  EXPECT_THAT(Links("[a](docs/rules/style/b.md) [b](docs/gone.md)",
                    "AGENTS.md"),
              ElementsAre(StartsWith("AGENTS.md:5: links docs/gone.md, ")));
}

TEST(RuleLinks, RefusesALinkToWhatIsNot) {
  EXPECT_THAT(Links("One.\n\nSee [gone](/docs/rules/process/gone.md)."),
              ElementsAre(StartsWith(
                  "docs/rules/style/a.md:7: links "
                  "docs/rules/process/gone.md, which does not exist")));
  EXPECT_THAT(Links("```text\n\n```\n[gone](gone.md)"),
              ElementsAre(StartsWith(
                  "docs/rules/style/a.md:8: links docs/rules/style/gone.md")));
  EXPECT_THAT(Links("[g][g]\n\n[g]: gone.md"),
              ElementsAre(StartsWith(
                  "docs/rules/style/a.md:7: links docs/rules/style/gone.md")));
}

TEST(RuleLinks, PassesOverWhatIsNoRuleFile) {
  for (std::string_view path :
       {"docs/rules/style/_sections.md", "docs/rules/when.md", "docs/a.md",
        "docs/rules/style/more/a.md", "docs/rules/style/a.txt"}) {
    EXPECT_THAT(Links("[gone](/gone.md)", path), IsEmpty()) << path;
  }
}

}  // namespace
}  // namespace groundrules
