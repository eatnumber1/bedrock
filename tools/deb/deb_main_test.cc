// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the program of the rule deb_package says of arguments that are wrong.
//
// No proof, and none tried: it reads and writes files, which crux-llvm has none
// of.
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace dcfs {
namespace {

using ::testing::HasSubstr;

TEST(DebMainTest, SaysWhatIsWrong) {
  std::string program = TestArgumentPath("deb");
  std::string out = absl::StrCat(::testing::TempDir(), "/out.deb");
  std::vector<std::pair<std::vector<std::string>, std::string>> wrong = {
      {{}, "OUT is needed"},
      {{out, "--file", "/a", "0648", program}, "Not an octal mode: 0648"},
      {{out, "--file", "/a", "06/4", program}, "Not an octal mode: 06/4"},
      {{out, "--file", "/a", "0644"}, "too few values: --file"},
      {{out, "--field", "Package"}, "too few values: --field"},
      {{out, "--script", "postinst"}, "too few values: --script"},
      {{out, "--conffile"}, "too few values: --conffile"},
      {{out, "--other", "a"}, "No such option, or too few values: --other"},
      {{out, "--field", "Package", ""}, "'Package'"},
      {{out, "--file", "/a", "0644", "/none"}, "/none"},
      {{out, "--script", "postinst", "/none"}, "/none"},
      // All that it is given is right, but for where the package goes.
      {{"/none/out.deb", "--field", "Package", "a", "--file", "/a", "0644",
        program, "--script", "postinst", program, "--conffile", "/a"},
       "/none/out.deb"}};
  for (auto &[arguments, message] : wrong) {
    arguments.insert(arguments.begin(), program);
    ASSERT_OK_AND_ASSIGN(ProgramRun run,
                         RunProgram(program, arguments, Capture::kOutput));
    EXPECT_NE(run.wait_status, 0);
    EXPECT_THAT(run.output, HasSubstr(message));
  }

  // So what it refused above is not everything.
  std::vector<std::string> right = {program, out};
  ASSERT_OK_AND_ASSIGN(ProgramRun run,
                       RunProgram(program, right, Capture::kOutput));
  EXPECT_EQ(run.wait_status, 0) << run.output;
}

}  // namespace
}  // namespace dcfs
