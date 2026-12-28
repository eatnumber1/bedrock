// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "weakens/weakens_config.h"

#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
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

class WeakensConfigRefuses : public ::testing::TestWithParam<Refused> {};

TEST_P(WeakensConfigRefuses, ALineThatDoesNotFit) {
  EXPECT_THAT(
      ParseWeakensConfig("weakens.conf",
                         std::string("# one\n").append(GetParam().line)),
      StatusIs(absl::StatusCode::kInvalidArgument,
               AllOf(HasSubstr("weakens.conf line 2 "),
                     HasSubstr(GetParam().says), HasSubstr("; fix: "))));
}

INSTANTIATE_TEST_SUITE_P(
    Lines, WeakensConfigRefuses,
    ::testing::Values(
        Refused{"tests | a/ | why", "starts with `tests`"},
        Refused{"test | a/", "is not `test | PATTERN | WHY`"},
        Refused{"test | a/ | ", "is not `test | PATTERN | WHY`"},
        Refused{"test |  | why", "is not `test | PATTERN | WHY`"},
        Refused{"test | /a/ | why", "starts with a `/`"},
        Refused{"macro | lean proof | why", "`lean proof` is not a name"},
        Refused{"exclusion | nightly | why", "`nightly` is not"},
        Refused{"exclusion | a.b.c | why", "`a.b.c` is not"},
        Refused{"list | nightly | why", "`nightly` is not"},
        Refused{"assertion | /a | Check | why", "`/a` starts with"},
        Refused{"assertion | a/ | a.b | why", "`a.b` is not a name"},
        Refused{"assertion | a/ | why", "is not `assertion | PATTERN"},
        Refused{"input | ops | why", "is not `input | KEY | DIRECTION | WHY`"},
        Refused{"input | o-p | grows | why", "`o-p` is not a name"},
        Refused{"input | ops | shrinks | why", "`shrinks`"},
        Refused{"labels", "is not `labels | WHY`"},
        Refused{"judge", "is not `judge | WORDS`"}));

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

}  // namespace
}  // namespace groundrules
