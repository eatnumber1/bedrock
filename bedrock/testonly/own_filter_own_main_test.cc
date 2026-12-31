// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: this binary has a main of its own and is run
// again with GTEST_FILTER and --gtest_filter, which crux-llvm cannot model.
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/statusor.h"
#include "bedrock/span_of.h"
#include "bedrock/subprocess.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace dcfs {
namespace {

using testing::HasSubstr;

// Set by main when the extra argument `child` is still there after
// InitGoogleTest. The child case returns at once, so a broken refusal
// lets the child pass and does not run this binary again.
bool is_child = false;

struct Child {
  bool ok = false;
  std::string output;
};

Child RunSelf(std::vector<std::string> flags,
              std::vector<std::pair<std::string, std::string>> environment) {
  std::vector<std::string> argv = {"own_filter_own_main_test"};
  argv.insert(argv.end(), flags.begin(), flags.end());
  absl::StatusOr<ProgramRun> run = RunProgram(
      "/proc/self/exe", argv, Capture::kOutput, {.environment = environment});
  if (!run.ok()) {
    ADD_FAILURE() << "cannot run this binary again: " << run.status();
    return {};
  }
  return {.ok = run->wait_status == 0, .output = run->output};
}

TEST(OwnFilterOwnMain, BothFiltersRefuseTheRun) {
  if (is_child) return;
  Child run =
      RunSelf({"--gtest_filter=OwnFilterOwnMain.BothFiltersRefuseTheRun",
               "child"},
              {{"GTEST_FILTER",
                "OwnFilterOwnMain.BothFiltersRefuseTheRun"}});
  EXPECT_FALSE(run.ok) << run.output;
  EXPECT_THAT(run.output, HasSubstr("--test_filter on a target with its own "
                                    "filter is not supported"));
}

void SetOwnMainChild() { is_child = true; }

}  // namespace
}  // namespace dcfs

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  ::testing::InitGoogleTest(&argc, argv);
  std::span<char *absl_nonnull> args =
      dcfs::SpanOf(argv, static_cast<size_t>(argc));
  for (std::string_view arg : args.subspan(1)) {
    if (arg == "child") dcfs::SetOwnMainChild();
  }
  return RUN_ALL_TESTS();
}
