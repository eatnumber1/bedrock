// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A program that is stripped of its symbols gives the addresses that it gave
// with them, and llvm-symbolizer finds their names in the program that has
// them.
//
// No proof: none tried, as the provers read LLVM's text, and llvm-strip changes
// the machine code's file.
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::ContainsRegex;

absl::StatusOr<std::string> OutputOf(const std::string &program,
                                     std::vector<std::string> arguments,
                                     std::string_view input = "") {
  arguments.insert(arguments.begin(), program);
  ASSIGN_OR_RETURN(
      ProgramRun run,
      RunProgram(program, arguments, Capture::kStdout, {.input = input}));
  EXPECT_EQ(run.wait_status, 0) << program;
  return std::move(run.output);
}

// The addresses of a trace as the program's file has them. The program lies
// where the kernel put it, at the start of some page; that page follows from
// the trace's last address, which is in `_start`, a short function.
std::string AddressesInFile(std::string_view trace, uint64_t start_in_file) {
  constexpr uint64_t kPage = 4096;
  std::vector<uint64_t> addresses;
  for (std::string_view line : absl::StrSplit(trace, '\n', absl::SkipEmpty())) {
    EXPECT_TRUE(absl::SimpleAtoi(line, &addresses.emplace_back())) << line;
  }
  if (addresses.empty()) return "";
  uint64_t moved_by = (addresses.back() - start_in_file) / kPage * kPage;
  for (uint64_t &address : addresses) {
    // One less: a return address may be the next function's first.
    address -= moved_by + 1;
  }
  return absl::StrJoin(addresses, "\n");
}

uint64_t StartInFile(std::string_view symbols) {
  for (std::string_view line : absl::StrSplit(symbols, '\n')) {
    uint64_t address = 0;
    if (line.ends_with(" _start") &&
        absl::SimpleHexAtoi(line.substr(0, line.find(' ')), &address)) {
      return address;
    }
  }
  ADD_FAILURE() << "no _start in " << symbols;
  return 0;
}

class StackUnwinderStrippedTest
    : public ::testing::TestWithParam<NamedInput<std::string_view>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(StackUnwinderStrippedTest, GivesAddressesThatTheWholeOneNames) {
  std::string whole = TestArgumentPath(GetParam().input);
  std::string stripped =
      TestArgumentPath(absl::StrCat(GetParam().input, "_stripped"));
  ASSERT_OK_AND_ASSIGN(std::string symbols,
                       OutputOf(TestArgumentPath("nm"), {whole}));
  uint64_t start = StartInFile(symbols);
  // libc is somewhere else, and its frames are `??` in both.
  auto names = [&](const std::string &program) -> absl::StatusOr<std::string> {
    ASSIGN_OR_RETURN(std::string trace, OutputOf(program, {}));
    return OutputOf(TestArgumentPath("symbolizer"),
                    {absl::StrCat("--obj=", whole), "--no-inlines"},
                    AddressesInFile(trace, start));
  };
  ASSERT_OK_AND_ASSIGN(std::string names_of_stripped, names(stripped));
  ASSERT_OK_AND_ASSIGN(std::string names_of_whole, names(whole));
  EXPECT_EQ(names_of_stripped, names_of_whole);
  EXPECT_THAT(names_of_stripped,
              ContainsRegex("WriteTrace(.|\n)*\n.*CallWriteTrace(.|\n)*\nmain\n"
                            "(.|\n)*\n_start\n"));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Programs, StackUnwinderStrippedTest,
    ::testing::Values(NamedInput<std::string_view>{"PositionIndependent",
                                                   "position_independent"},
                      NamedInput<std::string_view>{"Static", "static"}),
    CaseName());

}  // namespace
}  // namespace bedrock
