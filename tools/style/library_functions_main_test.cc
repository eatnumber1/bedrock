// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs the program library_functions. What the lint gives it is for
// //tools/tidy_plugin:definitions_test.
//
// No proof, and none tried: it starts the program, which reads files of any
// length into maps of strings.
#include <sys/wait.h>

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/case_name.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::testing::HasSubstr;

// What the program prints for `arguments`, and before it its status.
absl::StatusOr<std::string> Lists(const std::vector<std::string> &arguments) {
  std::vector<std::string> argv = {TestArgument("library_functions")};
  argv.insert(argv.end(), arguments.begin(), arguments.end());
  ASSIGN_OR_RETURN(ProgramRun run,
                   RunProgram(argv.front(), argv, Capture::kOutput));
  return absl::StrCat(WEXITSTATUS(run.wait_status), " ", run.output);
}

// Of a library with a.cc and a.h, whose sources gave `first` and `second`.
absl::StatusOr<std::string> RunOn(std::string_view first,
                                  std::string_view second) {
  std::string one = absl::StrCat(testing::TempDir(), "/one.txt");
  std::string two = absl::StrCat(testing::TempDir(), "/two.txt");
  RETURN_IF_ERROR(WriteStringToFile(one, first));
  RETURN_IF_ERROR(WriteStringToFile(two, second));
  return Lists({one, two, "--", "a.cc", "a.h"});
}

TEST(LibraryFunctionsTest, EachIsThereOnceInOrder) {
  EXPECT_THAT(RunOn("read a.cc\n"
                    "function b()\n  at a.cc:1\n  symbol _Z1bv\n"
                    "function h()\n  at a.h:1\n  template\n",
                    "read a.h\n"
                    "function h()\n  at a.h:1\n  template\n"
                    "function a()\n  at a.h:2\n"),
              IsOkAndHolds("0 function a()\n  at a.h:2\n"
                           "function b()\n  at a.cc:1\n  symbol _Z1bv\n"
                           "function h()\n  at a.h:1\n  template\n"));
}

struct Refusal {
  std::string_view second;
  std::string_view why;
};

class RefusalTest : public testing::TestWithParam<NamedInput<Refusal>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RefusalTest, SaysWhy) {
  EXPECT_THAT(
      RunOn("read a.cc\nfunction a()\n  at a.cc:1\n", GetParam().input.second),
      IsOkAndHolds(absl::StrCat(
          "1 library_functions: FAILED_PRECONDITION: not all functions "
          "can be listed:\n",
          GetParam().input.why, "\n")));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, RefusalTest,
    testing::Values(
        NamedInput<Refusal>{
            "WhatThePluginRefused",
            {"read a.h\nrefused a.h:1: no name\n", "refused a.h:1: no name"}},
        NamedInput<Refusal>{"ALineOfNoFunction",
                            {"read a.h\n  at a.h:1\n", "  at a.h:1"}},
        NamedInput<Refusal>{"AFileThatWasNotRead",
                            {"read b.h\n",
                             "a.h: the lint reads no source of the library "
                             "that includes it"}},
        NamedInput<Refusal>{"TwoOfOneName",
                            {"read a.h\nfunction a()\n  at a.h:1\n",
                             "not one definition has the name of function a()\n"
                             "  at a.cc:1\n  at a.h:1"}}),
    CaseName());

TEST(LibraryFunctionsTest, ItNeedsFilesThatAreThere) {
  EXPECT_THAT(Lists({"a.txt"}),
              IsOkAndHolds(HasSubstr("1 usage: library_functions")));
  EXPECT_THAT(Lists({"/no/such/file", "--"}),
              IsOkAndHolds(HasSubstr("1 library_functions: NOT_FOUND")));
}

}  // namespace
}  // namespace bedrock
