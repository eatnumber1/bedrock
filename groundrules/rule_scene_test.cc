// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: a scene keeps its words in std::string code that
// crux-llvm cannot run.
#include "groundrules/rule_scene.h"

#include "bedrock/testonly/assert_ok_and_assign.h"
#include "groundrules/rule_kinds.h"
#include "groundrules/rule_language.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

// A definition asks this of each thing, and some are named by no word.
TEST(SceneTest, MentionsNothingOfAThingThatNothingWasAskedOf) {
  ASSERT_OK_AND_ASSIGN(WordList words, WordList::Parse("term test\n"));
  Kinds kinds(words, {}, {});
  Scene scene(kinds);
  RuleNoun test;
  test.term = "test";
  int thing = scene.AddThing();
  EXPECT_FALSE(scene.Mentions(thing, test));
  scene.Know(thing, test);
  EXPECT_TRUE(scene.Mentions(thing, test));
}

}  // namespace
}  // namespace groundrules
