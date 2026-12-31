// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "weakens/weakens_config.h"

#include <optional>
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Pair;
using ::testing::UnorderedElementsAre;

TEST(WeakensConfig, EachKindOfLineIsRead) {
  ASSERT_OK_AND_ASSIGN(
      WeakensConfig config,
      ParseWeakensConfig("weakens.conf",
                         "# a comment\n"
                         "\n"
                         "test | core/proof/ | proofs\n"
                         "test | formal/MC_*.cfg | models\n"
                         "macro | lean_proof | a proof | is a test\n"
                         "exclusion | nightly.skipped | it runs less\n"
                         "list | core_proof.plants | crux finds each\n"
                         "assertion | core/proof/ | Check | crux proves it\n"
                         "assertion | core/ | Verify* | it stops the test\n"
                         "input | ops | grows | more work\n"
                         "input | kinds | gains | more kinds\n"
                         "labels | the gate asks for them\n"
                         "judge | the reviewer, or russ\n"));

  EXPECT_THAT(config.test_paths, ElementsAre("core/proof/", "formal/MC_*.cfg"));
  EXPECT_THAT(config.test_macros, UnorderedElementsAre("lean_proof"));
  EXPECT_THAT(config.exclusions, UnorderedElementsAre("nightly.skipped"));
  EXPECT_THAT(config.lists, UnorderedElementsAre("core_proof.plants"));
  EXPECT_THAT(AssertionNames("core/proof/x.cc", config),
              UnorderedElementsAre("Check", "Verify*"));
  EXPECT_THAT(AssertionNames("core/x_test.cc", config),
              UnorderedElementsAre("Verify*"));
  EXPECT_TRUE(IsAssertionOf("VerifyAll", {"Check", "Verify*"}));
  EXPECT_FALSE(IsAssertionOf("CheckAll", {"Check", "Verify*"}));
  EXPECT_THAT(config.input_keys,
              UnorderedElementsAre(Pair("ops", InputDirection::kGrows),
                                   Pair("kinds", InputDirection::kGains)));
  EXPECT_TRUE(config.asks_labels);
  EXPECT_EQ(config.judge, "the reviewer, or russ");
}

TEST(WeakensConfig, AFileOfExpectedOutcomesIsWhatTheFirstPatternThatFitsSays) {
  ASSERT_OK_AND_ASSIGN(
      WeakensConfig config,
      ParseWeakensConfig("weakens.conf",
                         "expected | a/*.failures | names | they may fail\n"
                         "expected | a/ | least | counts of checks\n"));

  EXPECT_EQ(ExpectationKindOf("a/x.failures", config), ExpectationKind::kNames);
  EXPECT_EQ(ExpectationKindOf("a/x.counts", config), ExpectationKind::kLeast);
  EXPECT_EQ(ExpectationKindOf("b/x.failures", config), std::nullopt);
}

TEST(WeakensConfig, AFileOfCommentsIsTheDefaults) {
  ASSERT_OK_AND_ASSIGN(WeakensConfig config,
                       ParseWeakensConfig("weakens.conf", "# nothing\n"));

  EXPECT_THAT(config.test_paths, IsEmpty());
  EXPECT_FALSE(config.asks_labels);
  EXPECT_EQ(config.judge, "the reviewer");
}

struct Refused {
  std::string_view line;
  std::string_view says;
};

TEST(WeakensConfig, RefusesALineThatDoesNotFit) {
  for (const Refused &refused : {
           Refused{.line = "tests | a/ | why", .says = "starts with `tests`"},
           Refused{.line = "test | a/",
                   .says = "is not `test | PATTERN | WHY`"},
           Refused{.line = "test | a/ | ",
                   .says = "is not `test | PATTERN | WHY`"},
           Refused{.line = "test |  | why",
                   .says = "is not `test | PATTERN | WHY`"},
           Refused{.line = "test | /a/ | why", .says = "starts with a `/`"},
           Refused{.line = "macro | lean proof | why",
                   .says = "`lean proof` is not a name"},
           Refused{.line = "exclusion | nightly | why",
                   .says = "`nightly` is not"},
           Refused{.line = "exclusion | a.b.c | why", .says = "`a.b.c` is not"},
           Refused{.line = "list | nightly | why", .says = "`nightly` is not"},
           Refused{.line = "assertion | /a | Check | why",
                   .says = "`/a` starts with"},
           Refused{.line = "assertion | a/ | a.b | why",
                   .says = "`a.b` is not a name"},
           Refused{.line = "assertion | a/ | why",
                   .says = "is not `assertion | PATTERN"},
           Refused{.line = "input | ops | why",
                   .says = "is not `input | KEY | DIRECTION | WHY`"},
           Refused{.line = "input | o-p | grows | why",
                   .says = "`o-p` is not a name"},
           Refused{.line = "input | ops | shrinks | why", .says = "`shrinks`"},
           Refused{.line = "expected | a | names",
                   .says = "is not `expected | PATTERN | KIND | WHY`"},
           Refused{.line = "expected | /a | names | why",
                   .says = "starts with a `/`"},
           Refused{.line = "expected | a | budgets | why",
                   .says = "has the kind `budgets`"},
           Refused{.line = "labels", .says = "is not `labels | WHY`"},
           Refused{.line = "judge", .says = "is not `judge | WORDS`"},
       }) {
    EXPECT_THAT(ParseWeakensConfig("weakens.conf",
                                   std::string("# one\n").append(refused.line)),
                StatusIs(absl::StatusCode::kInvalidArgument,
                         AllOf(HasSubstr("weakens.conf line 2 "),
                               HasSubstr(refused.says), HasSubstr("; fix: "))))
        << refused.line;
  }
}

TEST(WeakensConfig, AKeyGivenTwiceIsRefused) {
  EXPECT_THAT(ParseWeakensConfig("c",
                                 "input | a | grows | x\n"
                                 "input | a | gains | y\n"),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("c line 2 gives `a` a second time")));
}

TEST(WeakensConfig, APatternThatEndsInASlashIsEverythingBelow) {
  WeakensConfig config = {.test_paths = {"core/proof/", "test/*/data/"}};

  EXPECT_TRUE(IsConfiguredTest("core/proof/a/b.lean", config));
  EXPECT_TRUE(IsConfiguredTest("test/x/data/y/z", config));
  EXPECT_FALSE(IsConfiguredTest("core/proof", config));
  EXPECT_FALSE(IsConfiguredTest("core/proofs/a", config));
  EXPECT_FALSE(IsConfiguredTest("a/core/proof/b", config));
  EXPECT_FALSE(IsConfiguredTest("test/x/y/data/z", config));
}

TEST(WeakensConfig, AStarIsAnyTextWithoutASlash) {
  WeakensConfig config = {.test_paths = {"formal/MC_*.cfg", "a*b*c"}};

  EXPECT_TRUE(IsConfiguredTest("formal/MC_x.cfg", config));
  EXPECT_TRUE(IsConfiguredTest("formal/MC_.cfg", config));
  EXPECT_TRUE(IsConfiguredTest("abxbyc", config));
  EXPECT_FALSE(IsConfiguredTest("formal/MC_x/y.cfg", config));
  EXPECT_FALSE(IsConfiguredTest("formal/MC_x.cfg.bak", config));
  EXPECT_FALSE(IsConfiguredTest("axxc", config));
}

// No proof, and none tried: the reader makes strings and vectors of no
// bounded size.
TEST(WeakensConfig, ReadsALabelThatLeavesNothingToCheckInABuild) {
  ASSERT_OK_AND_ASSIGN(
      WeakensConfig config,
      ParseWeakensConfig("c", "vacuous | //l:n | @r//s:t | it is\n"));

  ASSERT_EQ(config.vacuous.size(), 1u);
  EXPECT_EQ(config.vacuous[0].label, "//l:n");
  EXPECT_EQ(config.vacuous[0].setting, "@r//s:t");
}

// No proof, and none tried: the reader makes strings and vectors of no
// bounded size.
TEST(WeakensConfig, RefusesALabelOrABuildThatIsNone) {
  EXPECT_THAT(ParseWeakensConfig("c", "vacuous | :n | //s:t | why"),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("`:n` is not a label")));
  EXPECT_THAT(ParseWeakensConfig("c", "vacuous | //l:n | tsan | why"),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("`tsan` is not a label")));
}

}  // namespace
}  // namespace groundrules
