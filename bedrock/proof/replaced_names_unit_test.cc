// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/replaced_names.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

TEST(ReplacedNamesTest, ANameThatIsStrongOnEitherSideIsReplaced) {
  DefinedNames strong = {.all = {"alone", "both", "weak"},
                         .strong = {"alone", "both"}};
  DefinedNames weak = {.all = {"both", "weak"}, .strong = {}};
  EXPECT_EQ(ReplacedNames(strong, weak), "both\n");
  EXPECT_EQ(ReplacedNames(weak, strong), "both\n");
}

TEST(ReplacedNamesTest, ANameThatIsWeakOnBothSidesIsNot) {
  DefinedNames weak = {.all = {"inline"}, .strong = {}};
  EXPECT_EQ(ReplacedNames(weak, weak), "");
}

}  // namespace
}  // namespace bedrock
