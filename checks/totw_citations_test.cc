// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the check reads text with regular expressions.
#include "checks/totw_citations.h"

#include <string>
#include <string_view>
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

// Kept apart from its number, so that this file cites none of these.
constexpr std::string_view kTip = "TotW #";

std::vector<std::string> RefusalsOf(std::string_view path,
                                    std::string_view text) {
  std::vector<Refusal> refusals;
  for (const TreeRefusal &refusal :
       TotwCitations(SourceTree({{std::string(path), std::string(text)}}))) {
    EXPECT_EQ(refusal.path, path);
    refusals.push_back(refusal.refusal);
  }
  return TextsOfRealRules(refusals);
}

std::vector<std::string> RefusalsOf(std::string_view text) {
  return RefusalsOf("a.cc", text);
}

auto Refuses(std::string_view place, std::string_view number) {
  return StartsWith(absl::StrCat(place, ": cites TotW #", number,
                                 ", which is not a published tip"));
}

TEST(TotwCitations, ATipThatDoesNotExistIsRefusedAtItsLine) {
  EXPECT_THAT(RefusalsOf(absl::StrCat("See ", kTip, "9999 for why.\n")),
              ElementsAre(Refuses("a.cc:1", "9999")));
  EXPECT_THAT(RefusalsOf(absl::StrCat("int x;\n// per ", kTip, "7 do this\n")),
              ElementsAre(Refuses("a.cc:2", "7")));
  // More than an int holds.
  EXPECT_THAT(RefusalsOf(absl::StrCat(kTip, "99999999999")),
              ElementsAre(Refuses("a.cc:1", "99999999999")));
}

TEST(TotwCitations, EveryFormIsRead) {
  for (std::string_view form :
       {"TotW #", "TotW ", "TOTW ", "totw/", "https://abseil.io/tips/",
        "Tip of the Week #", "tips of the week "}) {
    EXPECT_THAT(RefusalsOf(absl::StrCat(form, "42, ")), IsEmpty()) << form;
    EXPECT_THAT(RefusalsOf(absl::StrCat(form, "43, ")),
                ElementsAre(Refuses("a.cc:1", "43")))
        << form;
  }
}

TEST(TotwCitations, ACitationMayBeWrappedAndALineMayHoldTwo) {
  EXPECT_THAT(RefusalsOf(absl::StrCat("See TotW\n#", "9999 for why.\n")),
              ElementsAre(Refuses("a.cc:1", "9999")));
  EXPECT_THAT(
      RefusalsOf(absl::StrCat(kTip, "9998 and ", kTip, "9999")),
      ElementsAre(Refuses("a.cc:1", "9998"), Refuses("a.cc:1", "9999")));
}

TEST(TotwCitations, OtherNumbersAreNoCitations) {
  EXPECT_THAT(RefusalsOf("third_party/abseil_tips/ 25.32, bare tips/9999 and "
                         "tips for 2026\n"),
              IsEmpty());
  EXPECT_THAT(RefusalsOf("TotW 25.32 and TotW 2026-12 are not citations\n"),
              IsEmpty());
  EXPECT_THAT(RefusalsOf(absl::StrCat("TotW 25.32, then ", kTip, "9999.\n")),
              ElementsAre(Refuses("a.cc:1", "9999")));
}

TEST(TotwCitations, TheDocumentsAndTheCodeAreRead) {
  std::string text = absl::StrCat(kTip, "9999");
  for (std::string_view path : {"docs/style.md", "README.md", "a/b.h", "c.c"}) {
    EXPECT_THAT(RefusalsOf(path, text),
                ElementsAre(Refuses(absl::StrCat(path, ":1"), "9999")));
  }
  for (std::string_view path : {"docs/plan/log.md", "captures/a.txt"}) {
    EXPECT_THAT(RefusalsOf(path, text), IsEmpty()) << path;
  }
}

}  // namespace
}  // namespace groundrules
