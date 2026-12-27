// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// MakeCruxModule with LLVM's own programs, on modules written here.
#include <sys/wait.h>

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/environment.h"
#include "bedrock/proof/crux_module.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::HasSubstr;

// The module that MakeCruxModule makes of the bitcode of `text`. Its files are
// at `name` in the test's directory.
absl::StatusOr<std::string> Made(std::string_view name, std::string_view text) {
  std::string path = absl::StrCat(testing::TempDir(), "/", name);
  ASSIGN_OR_RETURN(auto environment, ReadEnvironment());
  std::string as = environment["LLVM_AS"];
  std::string input = absl::StrCat(path, ".bc");
  RETURN_IF_ERROR(WriteStringToFile(absl::StrCat(path, ".ll"), text));
  std::vector<std::string> argv = {as, absl::StrCat(path, ".ll"), "-o", input};
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(as, argv, Capture::kStdout));
  if (!WIFEXITED(run.wait_status) || WEXITSTATUS(run.wait_status) != 0) {
    return InvalidArgumentErrorBuilder() << "not a module: " << text;
  }
  std::string output = absl::StrCat(path, ".made.bc");
  RETURN_IF_ERROR(MakeCruxModule({.dis = environment["LLVM_DIS"],
                                  .as = as,
                                  .input = input,
                                  .output = output}));
  return ReadFileToString(output);
}

// A module with a source location at line `line`.
std::string LocationAt(int line) {
  return absl::StrCat(
      "%\"struct.std::__1::source_location::__impl\" = "
      "type { ptr, ptr, i32, i32 }\n"
      "@name = constant [2 x i8] c\"f\\00\"\n"
      "@where = constant %\"struct.std::__1::source_location::__impl\" "
      "{ ptr @name, ptr @name, i32 ",
      line, ", i32 7 }\n");
}

TEST(MakeCruxModuleTest, CodeThatMovedIsTheSameModule) {
  constexpr int kLine = 999;  // the next has one more digit
  absl::StatusOr<std::string> before = Made("moved", LocationAt(kLine));
  ASSERT_THAT(before, IsOk());
  // At the same path: a module holds the path of its bitcode.
  EXPECT_THAT(Made("moved", LocationAt(kLine + 1)), IsOkAndHolds(*before));
}

// A module with two types, each a struct in a template that takes a lambda:
// the first lambda at line 4 and the second at line `second`.
std::string TwoTypes(int second) {
  std::string type =
      absl::StrCat("%\"struct.Box<(lambda at a.cc:", second, ":36)>::In\"");
  return absl::StrCat(
      "%\"struct.Box<(lambda at a.cc:4:36)>::In\" = type { i32 }\n", type,
      " = type { i64 }\n"
      "@a = global %\"struct.Box<(lambda at a.cc:4:36)>::In\" "
      "zeroinitializer\n"
      "@b = global ",
      type, " zeroinitializer\n");
}

TEST(MakeCruxModuleTest, TwoTypesThatGetOneNameAreRefused) {
  EXPECT_THAT(Made("apart", TwoTypes(10)), IsOk());
  EXPECT_THAT(Made("clash", TwoTypes(5)),
              StatusIs(absl::StatusCode::kInternal, HasSubstr("llvm-as")));
}

}  // namespace
}  // namespace bedrock
