// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Looks at a list that the lint made of a library (library_functions.md).
//
// No proof, and none tried: it is what clang-tidy, which is not ours, reads in
// a build.
#include "absl/status/status_matchers.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::testing::HasSubstr;

// The build has made those of all libraries of //bedrock for this test, so each
// of their functions has a name, and each of their headers was read.
TEST(LibraryListsTest, HaveTheFunctionsOfTheLibrary) {
  EXPECT_THAT(
      ReadFileToString(TestArgument("functions")),
      IsOkAndHolds(HasSubstr(
          "function bedrock::syscalls::PollMilliseconds(absl::Duration)\n")));
}

}  // namespace
}  // namespace bedrock
