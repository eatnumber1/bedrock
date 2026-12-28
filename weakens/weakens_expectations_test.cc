// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tests and not proofs: no proof was tried. What is judged is found in a text
// of any length, by Abseil's hash map and libc++'s long strings, whose bodies a
// proof does not have (README.md, "Proofs"); what is left without them is one
// comparison of two numbers.
#include "weakens/weakens_expectations.h"

#include <string>
#include <utility>
#include <vector>

#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "weakens/weakens.h"
#include "weakens/weakens_config.h"

namespace groundrules {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

// The entries that a change from `before` to `after` loosens, in the order
// reported.
std::vector<std::string> Loosened(ExpectationKind kind, std::string before,
                                  std::string after) {
  std::vector<std::string> names;
  for (const WeakensFinding &finding :
       ExpectationFindings(kind, {.path = "a/list",
                                  .old_contents = std::move(before),
                                  .new_contents = std::move(after)})) {
    names.push_back(finding.name);
  }
  return names;
}

TEST(WeakensExpectations, AFindingShowsTheEntryBeforeAndAfter) {
  std::vector<WeakensFinding> raised = ExpectationFindings(
      ExpectationKind::kMost, {.path = "a/costs",
                               .old_contents = "# c\nt reads 43  # 42..43\n",
                               .new_contents = "# c\nt reads 44  # 42..44\n"});

  ASSERT_EQ(raised.size(), 1);
  EXPECT_EQ(raised[0].kind, WeakensFindingKind::kLoosened);
  EXPECT_EQ(raised[0].name, "t reads");
  EXPECT_EQ(raised[0].file, "a/costs");
  EXPECT_EQ(raised[0].line, 2);
  EXPECT_EQ(raised[0].old_text, "t reads 43  # 42..43");
  EXPECT_EQ(raised[0].new_text, "t reads 44  # 42..44");
  EXPECT_EQ(raised[0].rule, "a raised number: a run may cost more than before");
}

TEST(WeakensExpectations, OnlyAnAddedNameLoosensAListOfNames) {
  constexpr ExpectationKind kKind = ExpectationKind::kNames;
  EXPECT_THAT(Loosened(kKind, "a why\n", "a why\n\n# c\nb\twhy\n"),
              ElementsAre("b"));
  EXPECT_THAT(Loosened(kKind, "", "a\n"), ElementsAre("a"));
  // Another order, another reason and an entry that is gone.
  EXPECT_THAT(Loosened(kKind, "a why\nb why\nc\n", "b other\na why\n"),
              IsEmpty());
}

TEST(WeakensExpectations, ARowIsWhatIsBeforeItsReason) {
  constexpr ExpectationKind kKind = ExpectationKind::kRows;
  EXPECT_THAT(Loosened(kKind, "A 1 FAILURE x | why\n",
                       "A 1 FAILURE x | other\nA 2 FAILURE x | why\n"),
              ElementsAre("A 2 FAILURE x"));
}

TEST(WeakensExpectations, AnyOtherLineLoosensAListOfLines) {
  constexpr ExpectationKind kKind = ExpectationKind::kLines;
  EXPECT_THAT(Loosened(kKind, "a one\nb [a-z]+\n", "b [a-z]+\n"), IsEmpty());
  EXPECT_THAT(Loosened(kKind, "a one\nb [a-z]+\n", "a two\nb [a-z]+ \n"),
              ElementsAre("a two", "b [a-z]+ "));
}

TEST(WeakensExpectations, AnyLineAddedOrGoneLoosensAGoldenFile) {
  constexpr ExpectationKind kKind = ExpectationKind::kGolden;
  EXPECT_THAT(Loosened(kKind, "a\nb\n", "b\na\n"), IsEmpty());
  EXPECT_THAT(Loosened(kKind, "a\nb\n", "a\nc\n"), ElementsAre("b", "c"));
  EXPECT_THAT(Loosened(kKind, "a\n", "a\na\n"), ElementsAre("a [2]"));
  EXPECT_THAT(Loosened(kKind, "a\na\n", "a\n"), ElementsAre("a [2]"));
}

TEST(WeakensExpectations, ALowerOrRemovedNumberLoosensWhatARunHasToReach) {
  constexpr ExpectationKind kKind = ExpectationKind::kLeast;
  EXPECT_THAT(Loosened(kKind, "a 5\nb 7\n", "a 4\nb 8\nc 1\n"),
              ElementsAre("a"));
  EXPECT_THAT(Loosened(kKind, "a 5\nb 7\n", "b 7\n"), ElementsAre("a"));
  EXPECT_THAT(Loosened(kKind, "a 5\n", ""), ElementsAre("a"));
  // A line that no longer has a number holds a run to nothing.
  EXPECT_THAT(Loosened(kKind, "a 5\nb 7\n", "a five\n7\n"),
              ElementsAre("a", "b"));
  // Of two lines the lower counts, wherever it is.
  EXPECT_THAT(Loosened(kKind, "a 5\n", "a 4\na 5\n"), ElementsAre("a"));
  EXPECT_THAT(Loosened(kKind, "a 5\n", "a 5\na 4\n"), ElementsAre("a"));
}

TEST(WeakensExpectations, AHigherOrRemovedNumberLoosensWhatARunStaysWithin) {
  constexpr ExpectationKind kKind = ExpectationKind::kMost;
  EXPECT_THAT(Loosened(kKind, "t a 5\nt b 7\n", "t a 4\nt b 8\nt c 1\n"),
              ElementsAre("t b"));
  EXPECT_THAT(Loosened(kKind, "t a 5\n", "t b 5\n"), ElementsAre("t a"));
}

}  // namespace
}  // namespace groundrules
