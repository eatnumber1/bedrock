// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: each is an example of a list.
#include "tools/shared_state/unguarded_list.h"

#include <string>
#include <string_view>
#include <vector>

#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

// A list and what is wrong with it, beside one field that is written and one
// of the kind `other`.
struct ListCase {
  std::string_view name;
  std::string_view list;
  std::string_view wrong;  // a part of it, or nothing
  std::string other = "guarded";
};

class CompareWithListTest : public testing::TestWithParam<ListCase> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(CompareWithListTest, SaysWhatIsWrong) {
  std::vector<std::string> wrong = CompareWithList(
      {{.name = "Root::a", .kind = "written", .why = "f writes it"},
       {.name = "Root::b", .kind = GetParam().other, .why = "f writes it"}},
      GetParam().list);
  if (GetParam().wrong.empty()) {
    EXPECT_THAT(wrong, IsEmpty());
  } else {
    EXPECT_THAT(wrong, ElementsAre(HasSubstr(GetParam().wrong)));
  }
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Each, CompareWithListTest,
    testing::Values(
        ListCase{"Nothing",
                 "# shrink-only: bars:2\n\n# why\nRoot::a|written|a cache\n",
                 ""},
        ListCase{"AFindingThatIsNotListed", "# shrink-only: bars:2\n",
                 "Root::a|written is shared and unguarded: f writes it"},
        ListCase{"AnAtomic", "# shrink-only: bars:2\nRoot::a|written|a cache\n",
                 "", "atomic"},
        ListCase{"AFindingOfNoKnownKind",
                 "# shrink-only: bars:2\nRoot::a|written|a cache\n",
                 "Root::b|writen is shared", "writen"},
        ListCase{"ARowThatIsNoFinding",
                 "# shrink-only: bars:2\nRoot::a|written|a cache\n"
                 "Root::c|written|a cache\n",
                 "Root::c|written, which is no finding"},
        ListCase{"ARowOfHowAValuePasses",
                 "# shrink-only: bars:2\nRoot::a|written|a cache\n"
                 "Root::b|passes|counter\nRoot::a|owed|nothing passes\n",
                 ""},
        ListCase{"ARowOfNoKnownKind",
                 "# shrink-only: bars:2\nRoot::a|written|a cache\n"
                 "Root::b|guarded|by a lock\n",
                 "Root::b|guarded|by a lock has no kind"},
        ListCase{"ARowWithoutAReason",
                 "# shrink-only: bars:2\nRoot::a|written|a cache\n"
                 "Root::b|passes\n",
                 "Root::b|passes is no NAME|KIND|REASON"},
        ListCase{"ARowWithAnEmptyReason",
                 "# shrink-only: bars:2\nRoot::a|written|a cache\n"
                 "Root::b|passes|\n",
                 "Root::b|passes| is no NAME|KIND|REASON"},
        ListCase{"AListThatCouldGrow", "Root::a|written|a cache\n",
                 "could grow"}),
    CaseName());

}  // namespace
}  // namespace bedrock
