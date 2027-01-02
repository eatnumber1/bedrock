// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof tried: it is valgrind that sees what a program does.
#include "bedrock/testonly/trace_accesses.h"

// include-cleaner looks for WIFEXITED in <stdlib.h>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros' header
#include <stdlib.h>

#include <bit>
#include <cstdint>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Contains;
using ::testing::Not;

// What the program in valgrind stores to.
struct Stored {
  volatile uint64_t before = 0;
  volatile uint64_t within = 0;
  volatile uint64_t by_another_thread = 0;
  volatile uint64_t after = 0;
};

// At one place in both programs, as neither is moved (fully_static_link).
Stored &TheStored() {
  static Stored stored;
  return stored;
}

// How lackey writes a store to `word`.
std::string StoreTo(const volatile uint64_t &word) {
  return absl::StrFormat(" S %08x,%d", std::bit_cast<uintptr_t>(&word),
                         sizeof(word));
}

void Store() {
  Stored &stored = TheStored();
  stored.before = 1;
  TraceAccesses(true);
  stored.within = 1;
  std::thread([&stored] { stored.by_another_thread = 1; }).join();
  TraceAccesses(false);
  stored.after = 1;
}

TEST(TraceAccessesTest, TracesEveryThreadWhileItIsOnAndNothingElse) {
  // Set in the program that valgrind runs.
  constexpr std::string_view kTraced = "traced";
  if (FindTestArgument(kTraced).has_value()) {
    Store();
    return;
  }
  std::string log = absl::StrCat(::testing::TempDir(), "/log");
  std::string valgrind = TestArgument("valgrind");
  std::string lackey = TestArgument("lackey");
  ASSERT_OK_AND_ASSIGN(std::string program,
                       syscalls::readlink("/proc/self/exe"));
  std::vector<std::string> argv = {valgrind,
                                   "--tool=lackey",
                                   "--trace-mem=yes",
                                   absl::StrCat("--log-file=", log),
                                   program,
                                   absl::StrCat("--", kTraced, "=yes")};
  std::vector<std::pair<std::string, std::string>> variables = {
      {"VALGRIND_LIB", lackey.substr(0, lackey.rfind('/'))}};
  ASSERT_OK_AND_ASSIGN(
      ProgramRun run,
      RunProgram(valgrind, argv, Capture::kOutput,
                 {.environment = variables, .replace_environment = true}));
  ASSERT_TRUE(WIFEXITED(run.wait_status) && WEXITSTATUS(run.wait_status) == 0)
      << run.output;
  ASSERT_OK_AND_ASSIGN(std::string text, ReadFileToString(log));
  std::vector<std::string_view> lines = absl::StrSplit(text, '\n');
  const Stored &stored = TheStored();
  EXPECT_THAT(lines, Contains(StoreTo(stored.within)));
  EXPECT_THAT(lines, Contains(StoreTo(stored.by_another_thread)));
  EXPECT_THAT(lines, Not(Contains(StoreTo(stored.before))));
  EXPECT_THAT(lines, Not(Contains(StoreTo(stored.after))));
}

}  // namespace
}  // namespace bedrock
