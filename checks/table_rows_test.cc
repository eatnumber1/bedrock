// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/table_rows.h"

#include "checks/source_tree.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

TEST(TableRows, HasTheFieldsOfEachRow) {
  SourceTree tree({{"tools/a.txt", "# a | comment\n\n x |y z | \nw\n"}});
  EXPECT_THAT(TableRows(tree, "tools/a.txt"),
              ElementsAre(ElementsAre("x", "y z", ""), ElementsAre("w")));
}

TEST(TableRows, HasNoneOfAFileThatIsNotThere) {
  EXPECT_THAT(TableRows(SourceTree({}), "tools/a.txt"), IsEmpty());
}

}  // namespace
}  // namespace groundrules
