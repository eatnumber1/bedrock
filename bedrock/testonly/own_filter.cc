// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/own_filter.h"

#include <fcntl.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/log/check.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/fd.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_environment.h"
#include "bedrock/testonly/glob_match.h"
#include "gtest/gtest.h"

namespace bedrock {

namespace {

bool AnyPatternMatches(std::string_view patterns, std::string_view name) {
  return absl::c_any_of(absl::StrSplit(patterns, ':'),
                        [name](std::string_view pattern) {
                          return GlobMatches(pattern, name);
                        });
}

// Set by ApplyBothFilters, which own_filter_main calls. A binary with a
// main of its own never sets it.
bool both_filters_applied = false;

}  // namespace

bool GtestFilterMatches(std::string_view filter, std::string_view name) {
  size_t dash = filter.find('-');
  if (dash == std::string_view::npos) return AnyPatternMatches(filter, name);
  std::string_view positive = filter.substr(0, dash);
  std::string_view negative = filter.substr(dash + 1);
  if (positive.empty()) positive = "*";
  return AnyPatternMatches(positive, name) &&
         !AnyPatternMatches(negative, name);
}

std::optional<std::string> TargetGtestFilter(std::string_view cmdline) {
  std::optional<std::string> filter;
  for (std::string_view arg : absl::StrSplit(cmdline, '\0')) {
    if (absl::ConsumePrefix(&arg, "--gtest_filter=")) {
      filter = std::string(arg);
    }
  }
  return filter;
}

namespace {

// The cases of this binary whose names match both filters, as a gtest filter
// of those exact names. Empty when none match.
std::string ExactFilterOfBoth(std::string_view env, std::string_view target) {
  std::vector<std::string> names;
  ::testing::UnitTest *unit = ::testing::UnitTest::GetInstance();
  for (int suite = 0; suite < unit->total_test_suite_count(); ++suite) {
    const ::testing::TestSuite *test_suite = unit->GetTestSuite(suite);
    for (int test = 0; test < test_suite->total_test_count(); ++test) {
      const ::testing::TestInfo *info = test_suite->GetTestInfo(test);
      std::string name =
          absl::StrCat(info->test_suite_name(), ".", info->name());
      if (GtestFilterMatches(env, name) && GtestFilterMatches(target, name)) {
        names.push_back(std::move(name));
      }
    }
  }
  return absl::StrJoin(names, ":");
}

// Fails the run before its first case when both filters are there and
// ApplyBothFilters has not run: a main of the test's own would otherwise
// let gtest run the target's filter in place of GTEST_FILTER.
class OwnFilterEnvironment : public ::testing::Environment {
 public:
  void SetUp() override {
    if (both_filters_applied) return;
    std::optional<std::string> env = syscalls::getenv("GTEST_FILTER");
    if (!env.has_value() || env->empty()) return;
    absl::StatusOr<FileDescriptor> fd =
        syscalls::open("/proc/self/cmdline", O_RDONLY);
    CHECK_OK(fd);
    absl::StatusOr<std::string> cmdline = ReadAll(*fd);
    CHECK_OK(cmdline);
    std::optional<std::string> target = TargetGtestFilter(*cmdline);
    if (!target.has_value()) return;
    FAIL() << "--test_filter on a target with its own filter is not supported "
              "(the target's arguments hold --gtest_filter="
           << *target << ", which gtest would run in place of " << *env << ")";
  }
};

// Installed when the binary starts, before RUN_ALL_TESTS: the library is
// alwayslink. A main of the test's own, or own_filter_main, runs first;
// only a global's constructor runs before that main.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wglobal-constructors"
[[maybe_unused]] const ::testing::Environment *environment =
    ::testing::AddGlobalTestEnvironment(new OwnFilterEnvironment);
#pragma clang diagnostic pop

}  // namespace

// After InitGoogleMock: when GTEST_FILTER and the target's --gtest_filter are
// both there, run only the cases that match both. gtest applies the filter
// before Environment::SetUp, so this runs from main, after flags are parsed
// and before RUN_ALL_TESTS. A run with only one of the two filters is left
// as gtest has it.
int ApplyBothFilters() {
  both_filters_applied = true;
  std::optional<std::string> env = syscalls::getenv("GTEST_FILTER");
  if (!env.has_value() || env->empty()) return 0;
  absl::StatusOr<FileDescriptor> fd =
      syscalls::open("/proc/self/cmdline", O_RDONLY);
  CHECK_OK(fd);
  absl::StatusOr<std::string> cmdline = ReadAll(*fd);
  CHECK_OK(cmdline);
  std::optional<std::string> target = TargetGtestFilter(*cmdline);
  if (!target.has_value()) return 0;
  std::string both = ExactFilterOfBoth(*env, *target);
  if (both.empty()) {
    absl::FPrintF(stderr,
                  "no case matches both GTEST_FILTER=%s and --gtest_filter=%s\n",
                  *env, *target);
    return 1;
  }
  GTEST_FLAG_SET(filter, both);
  return 0;
}

}  // namespace bedrock
