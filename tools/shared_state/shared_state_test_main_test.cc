// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// That a shared_state_test fails, and what it then says. That it passes is for
// //tools/shared_state/testonly:example_test.
//
// No proof, and none tried: it is about a program's arguments and its files.
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::testing::HasSubstr;

// Fails unless the test with these arguments fails and says `message`.
void ExpectFails(std::vector<std::string> args, std::string_view message) {
  std::string judge = TestArgument("judge");
  args.insert(args.begin(), judge);
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunProgram(judge, args, Capture::kOutput));
  EXPECT_NE(run.wait_status, 0);
  EXPECT_THAT(run.output, HasSubstr(message));
}

TEST(SharedStateTestMainTest, SaysWhatIsWrong) {
  std::string facts = absl::StrCat(testing::TempDir(), "/facts");
  std::string half = absl::StrCat(testing::TempDir(), "/half");
  std::string list = absl::StrCat(testing::TempDir(), "/list");
  ASSERT_THAT(
      WriteStringToFile(
          facts,
          "calls\tmain\tserve\ndefined\tserve\tServe\n"
          "field\tRoot::a\tplain\tunguarded\tunguarded\tvalue\ta.h:1:5\n"
          "record\tRoot\tstruct\nwrites\tserve\tRoot::a\nend\t5\n"),
      IsOk());
  ASSERT_THAT(WriteStringToFile(half, "calls\tmain\tserve\n"), IsOk());
  ASSERT_THAT(WriteStringToFile(list, "# shrink-only: bars:2\n"), IsOk());
  ExpectFails({list, "Serve", "Root", "--", facts}, "Root::a|written");
  ExpectFails({list, "Serve", "--", facts}, "usage: ");
  ExpectFails({list, "Serve", "Root", facts}, "usage: ");
  ExpectFails({list, "Serve", "Root", "--", "/none"}, "/none");
  ExpectFails({list, "Serve", "Root", "--", half}, half);
  ExpectFails({list, "Serve", "Rot", "--", facts}, "root type Rot");
  ExpectFails({list, "Serve", "Root", "--lock=Mutex|it waits", "--", facts},
              "needs Mutex");
  ExpectFails({list, "Serve", "Root", "--lock=Mutex| ", "--", facts},
              "why is Mutex a lock");
  ExpectFails({"/none", "Serve", "Root", "--", facts}, "/none");
}

}  // namespace
}  // namespace bedrock
