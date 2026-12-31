// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/instruction_counts.h"

#include <malloc.h>

// include-cleaner looks for WIFEXITED in <stdlib.h>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros' header
#include <stdlib.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/container/flat_hash_map.h"
#include "absl/functional/function_ref.h"
#include "absl/log/check.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "bedrock/environment.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/instruction_pins.h"
#include "bedrock/testonly/synthetic_cpu.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "callgrind.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "valgrind.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::testing::IsEmpty;

// The argument that tells the program which operation is counted in it. Not set
// in the test that valgrind did not start.
constexpr std::string_view kOperation = "counted_operation";
// Those that instruction_counts_test.bzl sets: the files' paths.
constexpr std::string_view kPins = "instruction_pins";
constexpr std::string_view kValgrind = "valgrind";
constexpr std::string_view kCallgrind = "callgrind";
// What glibc reads as it starts, and a value of it: no lists of free blocks for
// each thread.
constexpr std::string_view kTunables = "GLIBC_TUNABLES";
constexpr std::string_view kNoThreadCache = "glibc.malloc.tcache_count=0";

// The CPU that valgrind shows the program: it answers cpuid itself, the same on
// every host that has AVX2. glibc picks its string functions by it.
constexpr std::string_view kSyntheticCpu =
    "Intel(R) Core(TM) i7-4910MQ CPU @ 2.90GHz leaf1=306c3,7ffafbff,bfebfbff "
    "leaf7=427aa,0,0";

// `shrink-only` is //grows:grows_tool's.
constexpr std::string_view kHeader =
    "# The instructions of each operation, counted by callgrind\n"
    "# (bedrock/testonly/instruction_counts.h) in the `-c opt` build. The\n"
    "# test fails when one is more than kInstructionPolicyPercent above or\n"
    "# below its number. The `fn/` rows are the functions with the most\n"
    "# instructions of their own, to say what moved. An operation makes\n"
    "# exactly the system calls that have a row `op/NAME:CALL`, and gets\n"
    "# memory from the heap `op/NAME:allocations` times.\n"
    "# shrink-only: count prefix=op/\n"
    "# op/NAME COUNT, fn/NAME<TAB>COUNT<TAB>FUNCTION\n";

using Environment = absl::flat_hash_map<std::string, std::string>;

constexpr std::string_view kLog = "log.";

// What valgrind wrote of the test's process and of its children.
absl::StatusOr<std::string> ReadLogs(const std::string &directory) {
  ASSIGN_OR_RETURN(std::vector<std::string> names, ListDirectory(directory));
  std::string logs;
  for (const std::string &name : names) {
    if (!name.starts_with(kLog)) continue;
    ASSIGN_OR_RETURN(std::string log,
                     ReadFileToString(absl::StrCat(directory, "/", name)));
    logs += log;
  }
  return logs;
}

// What the heap's users have of it, large blocks too, which malloc maps.
size_t HeapInUse() {
  struct mallinfo2 heap = mallinfo2();
  return heap.uordblks + heap.hblkhd;
}

// Has valgrind run this test for `operation`, and reads what it counted.
absl::StatusOr<OperationProfile> Count(const Environment &environment,
                                       std::string_view operation,
                                       const CountedOperations &operations) {
  std::string valgrind = TestArgument(kValgrind);
  std::string callgrind = TestArgument(kCallgrind);
  std::string directory =
      absl::StrCat(environment.at("TEST_TMPDIR"), "/", operation);
  RETURN_IF_ERROR(MakeDirectory(directory));
  ASSIGN_OR_RETURN(std::string program, syscalls::readlink("/proc/self/exe"));
  const ::testing::TestInfo &test =
      *::testing::UnitTest::GetInstance()->current_test_info();
  std::vector<std::string> argv = {
      valgrind, "--tool=callgrind",
      absl::StrCat("--callgrind-out-file=", directory, "/counted"),
      "--compress-strings=no", "--compress-pos=no",
      // One for each process. In one file, a forked child's lines and its
      // parent's cut each other in two.
      absl::StrCat("--log-file=", directory, "/", kLog, "%p"), program,
      absl::StrCat("--gtest_filter=", test.test_suite_name(), ".", test.name()),
      absl::StrCat("--", kOperation, "=", operation)};
  std::vector<std::pair<std::string, std::string>> variables = {
      {"VALGRIND_LIB", callgrind.substr(0, callgrind.rfind('/'))},
      {"TEST_TMPDIR", directory}};
  bool held = absl::c_linear_search(operations.held, operation);
  if (held) variables.emplace_back(kTunables, kNoThreadCache);
  ASSIGN_OR_RETURN(ProgramRun run, RunProgram(valgrind, argv, Capture::kOutput,
                                              {.environment = variables,
                                               .replace_environment = true}));
  absl::StatusOr<std::string> log = ReadLogs(directory);
  if (!WIFEXITED(run.wait_status) || WEXITSTATUS(run.wait_status) != 0) {
    // valgrind says in the log why it gave up.
    return InternalErrorBuilder()
           << operation << ": " << run.output << "\n"
           << (log.ok() ? *log : log.status().ToString());
  }
  // CountInstructions's dump. The one without a number is of the rest.
  ASSIGN_OR_RETURN(std::string dump,
                   ReadFileToString(absl::StrCat(directory, "/counted.1")));
  ASSIGN_OR_RETURN(OperationProfile profile,
                   ParseCallgrindDump(dump, operations.code));
  RETURN_IF_ERROR(log.status());
  profile.exact = SystemCallsInLog(*log);
  if (operations.allocations && profile.allocations > 0) {
    profile.exact[kAllocations] = profile.allocations;
  }
  if (held) {
    ASSIGN_OR_RETURN(std::string bytes, ReadFileToString(absl::StrCat(
                                            directory, "/", kHeldBytes)));
    CHECK(absl::SimpleAtoi(bytes, &profile.exact[kHeldBytes])) << bytes;
  }
  return profile;
}

}  // namespace

void CountInstructions(std::string_view operation,
                       absl::FunctionRef<void()> counted) {
  std::string name(operation);
  // NOLINTBEGIN(cppcoreguidelines-pro-type-cstyle-cast): the macros' own.
  VALGRIND_CLO_CHANGE("--trace-syscalls=yes");
  CALLGRIND_ZERO_STATS;
  counted();
  CALLGRIND_DUMP_STATS_AT(name.c_str());
  VALGRIND_CLO_CHANGE("--trace-syscalls=no");
  // NOLINTEND(cppcoreguidelines-pro-type-cstyle-cast)
}

void CountHeld(std::string_view operation, absl::FunctionRef<void()> counted) {
  ASSERT_EQ(ReadEnvironment()[kTunables], kNoThreadCache)
      << operation << " is not in CountedOperations::held";
  size_t before = HeapInUse();
  CountInstructions(operation, counted);
  size_t after = HeapInUse();
  ASSERT_GE(after, before);
  ASSERT_THAT(
      WriteStringToFile(absl::StrCat(::testing::TempDir(), "/", kHeldBytes),
                        absl::StrCat(after - before)),
      IsOk());
}

void ExpectPinnedInstructions(const CountedOperations &operations,
                              absl::FunctionRef<void(std::string_view)> run) {
  if (std::optional<std::string> counted = FindTestArgument(kOperation);
      counted.has_value()) {
    ASSERT_EQ(SyntheticCpu(), kSyntheticCpu)
        << "the numbers are those of another CPU: has this host no AVX2?";
    run(*counted);
    return;
  }
  Environment environment = ReadEnvironment();
  std::string path = TestArgument(kPins);
  ASSERT_OK_AND_ASSIGN(std::string text, ReadFileToString(path));
  ASSERT_OK_AND_ASSIGN(auto pins, ParsePins(text));
  absl::btree_map<std::string, OperationProfile> measured;
  for (std::string_view operation : operations.names) {
    absl::StatusOr<OperationProfile> profile =
        Count(environment, operation, operations);
    ASSERT_TRUE(profile.ok()) << operation << ": " << profile.status();
    ASSERT_EQ(profile->name, operation);
    EXPECT_THAT(profile->unexpected, IsEmpty())
        << operation << ": code of the test that would be counted";
    measured[std::string(operation)] = *std::move(profile);
  }
  std::vector<std::string> failures = ComparePins(pins, measured);
  if (failures.empty()) return;
  const std::string &outputs = environment.at("TEST_UNDECLARED_OUTPUTS_DIR");
  EXPECT_THAT(
      WriteStringToFile(absl::StrCat(outputs, "/", NameOf(path)),
                        RenderPins(kHeader, operations.names, pins, measured)),
      IsOk());
  ADD_FAILURE() << absl::StrJoin(failures, "\n") << "\n"
                << HowToCopy(outputs, path);
}

}  // namespace bedrock
