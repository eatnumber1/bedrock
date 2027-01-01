// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs the program same_files. No proof of it was tried: what it says of a file
// depends on what the kernel reads.
#include <sys/wait.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::testing::HasSubstr;
using ::testing::TestWithParam;
using ::testing::ValuesIn;

struct Case {
  std::string_view name;
  // Below the temporary directory, where original/a, original/b, copy/a and
  // copy/b are the same as each other by name, and changed/b has one other
  // byte.
  std::vector<std::string_view> arguments;
  int exit_code;
  std::string_view says;
};

class SameFilesTest : public TestWithParam<Case> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(SameFilesTest, Judges) {
  std::string directory = absl::StrCat(testing::TempDir(), "/");
  for (const auto &[file, contents] :
       std::vector<std::pair<std::string_view, std::string_view>>{
           {"original/a", "one\n"},
           {"original/b", "two\n"},
           {"copy/a", "one\n"},
           {"copy/b", "two\n"},
           {"changed/b", "twO\n"}}) {
    ASSERT_THAT(dcfs::ScriptWriteFile(absl::StrCat(directory, file), contents),
                IsOk());
  }
  std::string program = TestArgument("same_files");
  std::vector<std::string> argv = {program};
  for (std::string_view argument : GetParam().arguments) {
    argv.push_back(argument == "--" ? "--" : absl::StrCat(directory, argument));
  }
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunProgram(program, argv, Capture::kOutput));
  EXPECT_EQ(WEXITSTATUS(run.wait_status), GetParam().exit_code);
  EXPECT_THAT(run.output, HasSubstr(GetParam().says));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    All, SameFilesTest,
    ValuesIn<Case>({
        {"Same", {"original/a", "original/b", "--", "copy/b", "copy/a"}, 0, ""},
        {"OneByteChanged",
         {"original/a", "original/b", "--", "copy/a", "changed/b"},
         1,
         "changed/b is not "},
        {"NoCopy",
         {"original/a", "original/b", "--", "copy/a"},
         1,
         "original/b has no copy"},
        {"CopyOfNothing",
         {"original/a", "--", "copy/a", "copy/b"},
         1,
         "copy/b is a copy of nothing"},
        {"UnreadableOriginal", {"missing/a", "--", "copy/a"}, 1, "missing/a"},
        {"UnreadableCopy", {"original/a", "--", "missing/a"}, 1, "missing/a"},
        {"NoOriginals", {"--", "copy/a"}, 2, "usage: "},
        {"NoSeparator", {"original/a", "copy/a"}, 2, "usage: "},
    }),
    [](const testing::TestParamInfo<Case> &test) {
      return std::string(test.param.name);
    });

}  // namespace
}  // namespace bedrock
