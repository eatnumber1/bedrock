// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/agents_md.h"

#include <string>
#include <string_view>

#include "absl/container/btree_map.h"
#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "groundrules/left_out.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::HasSubstr;
using ::testing::Not;

std::string RuleText(std::string_view title, std::string_view body) {
  return absl::StrCat("---\ntitle: ", title, "\n---\n\n", body);
}

// The files of `texts`, each linked by its path.
absl::btree_map<std::string, RulePage> Local(
    const absl::btree_map<std::string, std::string> &texts) {
  absl::btree_map<std::string, RulePage> files;
  for (const auto &[path, contents] : texts) {
    files[path] = {.contents = contents, .link = path};
  }
  return files;
}

TEST(AgentsPageTest, PutsARuleWhereTheTemplateNamesIt) {
  absl::btree_map<std::string, RulePage> files = Local(
      {{"docs/rules/style/a.md",
        RuleText("No timers",
                 "- Code must\n  wait.\n- A timer is bad.\n\n"
                 "<!-- background -->\n\nWhy.\n")},
       {"docs/rules/style/b.md", RuleText("Unnamed", "Code must run.\n")}});
  EXPECT_THAT(
      AgentsPage("# Page\n\n<!-- rule: style/a -->\n\nThe end.\n", files),
      IsOkAndHolds("# Page\n\n"
                   "- [No timers](docs/rules/style/a.md): Code must wait. A "
                   "timer is bad.\n\nThe end.\n"));
}

TEST(AgentsPageTest, LinksARuleToWhereItsFileIs) {
  EXPECT_THAT(AgentsPage("<!-- rule: style/a -->",
                         {{"docs/rules/style/a.md",
                           {.contents = RuleText("A", "Code must run."),
                            .link = "https://x/a.md"}}}),
              IsOkAndHolds("- [A](https://x/a.md): Code must run."));
}

TEST(AgentsPageTest, KeepsALineThatOnlyStartsAsAMark) {
  EXPECT_THAT(AgentsPage("<!-- rule: style/a", {}),
              IsOkAndHolds("<!-- rule: style/a"));
}

TEST(AgentsPageTest, WrapsAnItemButNotInsideCodeOrALink) {
  absl::btree_map<std::string, RulePage> files = Local(
      {{"docs/rules/style/a.md",
        RuleText("Two words",
                 "A commit must carry a line. Code must use `one long name of "
                 "code` in a place.")}});
  EXPECT_THAT(
      AgentsPage("<!-- rule: style/a -->", files),
      IsOkAndHolds(
          "- [Two words](docs/rules/style/a.md): A commit must carry a "
          "line. Code must use\n  `one long name of code` in a place."));
}

TEST(AgentsPageTest, KeepsALongLinkBesideTheMarkOfItsItem) {
  constexpr std::string_view kName =
      "a-name-that-is-so-long-that-its-link-does-not-fit-on-one-line-of-text";
  absl::btree_map<std::string, RulePage> files =
      Local({{absl::StrCat("docs/rules/style/", kName, ".md"),
              RuleText("A title", "Code must run.")}});
  EXPECT_THAT(
      AgentsPage(absl::StrCat("<!-- rule: style/", kName, " -->"), files),
      IsOkAndHolds(absl::StrCat("- [A title](docs/rules/style/", kName,
                                ".md):\n  Code must run.")));
}

TEST(AgentsPageTest, RefusesARuleItCannotPlace) {
  absl::btree_map<std::string, RulePage> files = Local(
      {{"docs/rules/style/a.md", RuleText("A", "Code must run.")},
       {"docs/rules/style/b.md", "No front matter."},
       {"docs/rules/style/c.md", "---\nid: rule-c\n---\n\nCode must run."}});
  auto refused = [](std::string_view message) {
    return StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr(message));
  };
  EXPECT_THAT(AgentsPage("<!-- rule: style/x -->", files),
              refused("docs/rules/style/x.md is no rule file"));
  EXPECT_THAT(AgentsPage("<!-- rule: style/b -->", files),
              refused("docs/rules/style/b.md: has no front matter"));
  EXPECT_THAT(AgentsPage("<!-- rule: style/c -->", files),
              refused("docs/rules/style/c.md has no title"));
  EXPECT_THAT(
      AgentsPage("<!-- rule: style/a -->\n<!-- rule: style/a -->", files),
      refused("docs/rules/style/a.md stands twice"));
}

// The page of a project that leaves `left_out` out of three shared rules.
absl::StatusOr<std::string> PageWithout(std::string_view template_text,
                                        const LeftOut &left_out) {
  absl::btree_map<std::string, RulePage> files =
      Local({{"docs/rules/style/a.md", RuleText("A", "Code must run.")},
             {"docs/rules/style/b.md", RuleText("B", "Code must stop.")},
             {"docs/rules/style/off-page.md", RuleText("O", "Code must be.")},
             {"docs/rules/own/c.md", RuleText("C", "Code must wait.")}});
  return AgentsPage(template_text, files,
                    {.template_text = "# Shared\n\nIts own prose.\n\n"
                                      "## First\n\n<!-- rule: style/a -->\n\n"
                                      "## Second\n\n<!-- rule: style/b -->\n",
                     .index_link = "https://x/index.md",
                     .left_out = left_out});
}

constexpr std::string_view kProject =
    "# Project\n\n<!-- shared rules -->\n\n## Ours\n\n<!-- rule: own/c -->\n";

TEST(AgentsPageTest, TheSharedSectionsStandWhereTheTemplateAsks) {
  EXPECT_THAT(
      PageWithout(kProject, {}),
      IsOkAndHolds(
          "# Project\n\n"
          "## First\n\n- [A](docs/rules/style/a.md): Code must run.\n\n"
          "## Second\n\n- [B](docs/rules/style/b.md): Code must stop.\n\n"
          "## The other shared rules\n\n"
          "[The index](https://x/index.md) has every shared rule, also those "
          "that are not\non this page. Look there for the rules of what you "
          "are "
          "about to do.\n\n"
          "## Ours\n\n- [C](docs/rules/own/c.md): Code must wait.\n"));
}

TEST(AgentsPageTest, ARuleThatIsLeftOutIsListedWithItsReason) {
  absl::StatusOr<std::string> page =
      PageWithout(kProject, {{"docs/rules/style/a.md", "Nothing runs."},
                             {"docs/rules/style/off-page.md", "Nothing is."}});
  EXPECT_THAT(page, IsOkAndHolds(HasSubstr(
                        "These shared rules do not hold here:\n\n"
                        "- [A](docs/rules/style/a.md): Nothing runs.\n"
                        "- [O](docs/rules/style/off-page.md): Nothing is.\n")));
  EXPECT_THAT(page, IsOkAndHolds(Not(HasSubstr("Code must run."))));
}

TEST(AgentsPageTest, RefusesARuleLeftOutToNoEffect) {
  auto refused = [](std::string_view message) {
    return StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr(message));
  };
  EXPECT_THAT(PageWithout(kProject, {{"docs/rules/style/x.md", "Why."}}),
              refused("docs/rules/style/x.md is no rule file"));
  const LeftOut a = {{"docs/rules/style/a.md", "Why."}};
  EXPECT_THAT(PageWithout("<!-- rule: style/b -->", a),
              refused("style/a.md is left out, but the template has no line "
                      "<!-- shared rules -->"));
  EXPECT_THAT(PageWithout("<!-- shared rules -->\n<!-- rule: style/a -->", a),
              refused("style/a.md is left out, but the template names it"));
}

TEST(AgentsPageTest, RefusesASharedRuleThatTheTemplateAlsoNames) {
  EXPECT_THAT(PageWithout("<!-- shared rules -->\n<!-- rule: style/a -->", {}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("docs/rules/style/a.md stands twice")));
}

TEST(AgentsPageTest, RefusesASharedTemplateWithoutASection) {
  EXPECT_THAT(AgentsPage("<!-- shared rules -->", {}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("the shared template has no section")));
}

TEST(RulesIndexTest, ListsTheRulesByTopicAndWhenTheyApply) {
  EXPECT_THAT(
      RulesIndex(Local(
          {{"docs/rules/agents/a.md",
            "---\ntitle: A\napplies_when: You wait.\n---\n\nCode must run.\n"},
           {"docs/rules/style/b.md", RuleText("B", "Code must stop.")},
           {"docs/rules/style/c.md", RuleText("C", "Code must wait.")}})),
      IsOkAndHolds(HasSubstr(
          "# The shared rules\n\n"
          "## agents\n\n"
          "- [A](docs/rules/agents/a.md): Code must run. When: You wait.\n\n"
          "## style\n\n"
          "- [B](docs/rules/style/b.md): Code must stop.\n"
          "- [C](docs/rules/style/c.md): Code must wait.\n")));
}

}  // namespace
}  // namespace groundrules
