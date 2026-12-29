// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check of //tools/toolchain:toolchain_hermetic_test passes a probe of the
// pinned toolchain and refuses each leak of the host's in testdata/probe_bad_*,
// as a library of the host's behind a symlink that looks like ours, and a tool
// that failed or has no record.
//
// No proof, and none tried: what a leak looks like is known only from such
// records, and a proof would need the check itself as its claim.
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/toolchain/toolchain_hermetic.h"

namespace dcfs {
namespace {

using ::testing::Each;
using ::testing::IsEmpty;
using ::testing::Not;

// A short list: the probe's real one is in tools/toolchain/toolchain_probe.bzl.
const std::vector<std::string> &Tools() {
  static const absl::NoDestructor<std::vector<std::string>> kTools(
      {"clang", "ld.lld", "llvm-ar"});
  return *kTools;
}

absl::StatusOr<std::string> Fixture(std::string_view name) {
  return ReadFileToString(absl::StrCat(TestArgument("fixtures"), "/", name));
}

// Each library and program line is followed by what the resolver says of its
// path, and a path that does not resolve by an empty `real:`.
TEST(ToolchainHermeticSelfCheckTest, TheRealPathFollowsEachFileLine) {
  std::string filtered =
      "  5:\tcalling init: /a/../lib/x.so\n  5:\tinitialize program: /a/p\n"
      "  5:\tsomething else\n";
  std::string with_real = AddRealPaths(filtered, [](std::string_view path) {
    return path == "/a/p" ? std::string() : absl::StrCat("/r", path);
  });
  EXPECT_EQ(with_real,
            "  5:\tcalling init: /a/../lib/x.so\nreal: /r/a/../lib/x.so\n"
            "  5:\tinitialize program: /a/p\nreal: \n"
            "  5:\tsomething else\n");
}

// The toolchain runs from the execution root, from the output base's external/
// (on a GitHub runner) or from a local sandbox, whose execution root is
// OUTPUT_BASE/sandbox/linux-sandbox/N/execroot/_main; in the last two its
// libraries resolve into OUTPUT_BASE/external.
TEST(ToolchainHermeticSelfCheckTest, AGoodProbeIsAccepted) {
  for (std::string_view name : {"probe_good.txt", "probe_good_output_base.txt",
                                "probe_good_sandbox.txt"}) {
    ASSERT_OK_AND_ASSIGN(std::string probe, Fixture(name));
    EXPECT_THAT(CheckToolchainProbe(probe, Tools()), IsEmpty()) << name;
  }
}

class BadProbeTest : public ::testing::TestWithParam<std::string> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(BadProbeTest, IsRejectedWithAReason) {
  ASSERT_OK_AND_ASSIGN(std::string probe,
                       Fixture(absl::StrCat("probe_bad_", GetParam(), ".txt")));
  std::vector<std::string> found = CheckToolchainProbe(probe, Tools());
  EXPECT_THAT(found, Not(IsEmpty()));
  EXPECT_THAT(found, Each(Not(IsEmpty())));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    EveryLeak, BadProbeTest,
    ::testing::Values("include", "files", "loaded", "loaded_nix", "loaded_app",
                      "loaded_lookalike", "loaded_relative", "linker_host",
                      "config", "tool_missing", "tool_rc", "tool_unrecorded",
                      "output_base_other", "output_base_depth",
                      "loaded_root_lib", "linker_host_only", "loaded_symlink"));

}  // namespace
}  // namespace dcfs
