// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The file sets of @llvm_toolchain's cc_toolchain that run a tool each reach
// every file of @llvm_release's runtime_libs: RUNTIME is the file of the labels
// of runtime_libs and FILE_SETS the `NAME=FILE` of each file set
// (//tools/toolchain:toolchain_files_*, genquery outputs), separated by spaces.
//
// No proof, and none tried: the file sets are of the build, which no prover
// reads.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_split.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/toolchain/toolchain_hermetic.h"

namespace dcfs {
namespace {

using ::testing::IsEmpty;

TEST(ToolchainLibsDeclaredTest, EveryFileSetHasTheRuntimeLibraries) {
  ASSERT_OK_AND_ASSIGN(std::string runtime,
                       ReadFileToString(TestArgument("runtime")));
  std::vector<std::pair<std::string, std::string>> file_sets;
  for (std::string_view arg : absl::StrSplit(TestArgument("file_sets"), ' ')) {
    std::pair<std::string, std::string> name_and_file =
        absl::StrSplit(arg, absl::MaxSplits('=', 1));
    ASSERT_OK_AND_ASSIGN(std::string labels,
                         ReadFileToString(name_and_file.second));
    file_sets.emplace_back(name_and_file.first, std::move(labels));
  }
  EXPECT_THAT(CheckToolchainDeclared(runtime, file_sets), IsEmpty());
}

}  // namespace
}  // namespace dcfs
