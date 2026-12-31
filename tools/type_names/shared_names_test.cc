// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The test of type_names.bzl's shared_names_test. That it can fail is
// type_names_test.cc's.
#include <string>
#include <string_view>

#include "absl/container/btree_set.h"
#include "absl/strings/str_split.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/type_names/type_names.h"

namespace bedrock {
namespace {

using ::testing::IsEmpty;
using ::testing::Not;

// No proof, and none tried: it compares what clang wrote of a whole program.
TEST(SharedNamesTest, NoTwoTypesThatAreLinkedTogetherHaveOneName) {
  ASSERT_OK_AND_ASSIGN(std::string lists,
                       ReadFileToString(TestArgument("type_lists")));
  absl::btree_set<DefinedType> types;
  for (std::string_view list :
       absl::StrSplit(lists, '\n', absl::SkipWhitespace())) {
    ASSERT_OK_AND_ASSIGN(std::string lines, ReadFileToString(list));
    ASSERT_OK_AND_ASSIGN(absl::btree_set<DefinedType> more, ParseTypes(lines));
    types.merge(more);
  }
  EXPECT_THAT(types, Not(IsEmpty())) << "no type was found at all";
  EXPECT_THAT(SharedNames(types), IsEmpty())
      << "the linker takes the code of one for the other; fix: rename one, or "
         "put it in an unnamed namespace";
}

}  // namespace
}  // namespace bedrock
