// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a guest target is given as --expected-skips (test/qemu/qemu_test.bzl),
// read from the rules themselves: a matrix target carries the names of its
// own file system and the common ones, sorted, and not another's; and under
// ASan the flag holds the ASan list as well (a select()). The `args` of a
// rule is a select, which the environment holds whole.
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/match.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/test_environment_value.h"

namespace dcfs {
namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;

constexpr std::string_view kAsanBuild = "//tools/build_settings:asan_build";

// The label of the select() branch that holds `needle`: the last `Label("...")`
// before it.
std::string LabelOf(const std::string &args, const std::string &needle) {
  size_t at = args.find(needle);
  size_t label = args.rfind("Label(\"", at);
  if (at == std::string::npos || label == std::string::npos) return "";
  return args.substr(label, args.find(')', label) - label + 1);
}

// A UML target always has the flag, as a QEMU one does, so that uml_runner
// holds its guest to a list (empty here) and a skip cannot pass unseen.
TEST(ExpectedSkipsArgsTest, AUmlTargetAlwaysPassesTheFlag) {
  std::string uml = TestEnvironmentValue("ARGS_UML");
  EXPECT_TRUE(absl::StrContains(uml, "\"--expected-skips=\"")) << uml;
}

// The `--expected-skips=` arguments of `args`, in order: the ASan branch of the
// select, the MSan branch, the TSan branch, then the default.
std::vector<std::string> SkipsFlags(const std::string &args) {
  std::vector<std::string> flags;
  constexpr std::string_view flag = "\"--expected-skips=";
  for (size_t at = args.find(flag); at != std::string::npos;
       at = args.find(flag, at + 1)) {
    flags.push_back(args.substr(at, args.find('"', at + 1) + 1 - at));
  }
  return flags;
}

// A UML twin is held to its QEMU target's list, plain, under ASan, under MSan
// and under TSan (which have no names of their own here).
void ExpectTwinHasTheSameSkips(const std::string &qemu,
                               const std::string &uml) {
  EXPECT_THAT(SkipsFlags(qemu),
              ElementsAre("\"--expected-skips=alpha,?beta,gamma\"",
                          "\"--expected-skips=alpha,?beta\"",
                          "\"--expected-skips=alpha,?beta\"",
                          "\"--expected-skips=alpha,?beta\""))
      << qemu;
  EXPECT_EQ(SkipsFlags(uml), SkipsFlags(qemu)) << uml;
  EXPECT_THAT(LabelOf(qemu, "gamma"), HasSubstr(kAsanBuild)) << qemu;
  EXPECT_THAT(LabelOf(uml, "gamma"), HasSubstr(kAsanBuild)) << uml;
}

struct TwinVariables {
  std::string_view name;
  std::string qemu;
  std::string uml;
};

class ExpectedSkipsTwinTest : public testing::TestWithParam<TwinVariables> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(ExpectedSkipsTwinTest, HasItsQemuTargetsSkips) {
  ExpectTwinHasTheSameSkips(TestEnvironmentValue(GetParam().qemu),
                            TestEnvironmentValue(GetParam().uml));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, ExpectedSkipsTwinTest,
    testing::Values(TwinVariables{"ACcTestsUmlTwinHasItsQemuTargetsSkips",
                                  "ARGS_FIXTURE_CC", "ARGS_FIXTURE_CC_UML"},
                    TwinVariables{"AShellTestsUmlTwinHasItsQemuTargetsSkips",
                                  "ARGS_FIXTURE_SH", "ARGS_FIXTURE_SH_UML"}),
    bedrock::CaseName());

// The fixtures above are test targets that must never run: their skips are
// made up. Each, and each twin, is compatible with no platform, so Bazel
// skips it and no list has to keep it out of a suite.
TEST(ExpectedSkipsArgsTest, EachFixtureIsCompatibleWithNoPlatform) {
  EXPECT_TRUE(absl::StrContains(TestEnvironmentValue("NEVER_COMPAT"),
                                "platforms//:incompatible"));
  std::string initramfs = TestEnvironmentValue("CC_INITRAMFS_SRCS");
  EXPECT_TRUE(absl::StrContains(initramfs, ":expected_skips_fixture_never"))
      << initramfs;
  for (std::string_view name : {"SH_COMPAT", "SH_UML_COMPAT"}) {
    std::string compat = TestEnvironmentValue(name);
    EXPECT_TRUE(absl::StrContains(compat, "platforms//:incompatible"))
        << name << ": " << compat;
  }
}

}  // namespace
}  // namespace dcfs
