// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// The tree of each architecture is prepared for it: the compile command that
// kbuild gives a file names that architecture. No proof: kbuild writes the log,
// and bedrock/proof does not run it.
#include <string>
#include <string_view>
#include <utility>

#include "absl/container/btree_map.h"
#include "absl/strings/match.h"
#include "absl/strings/str_split.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"

namespace dcfs {
namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::Pair;

// The command that compiles fs/fuse/ioctl.c, or "" if the log has none.
std::string CommandOf(std::string_view log) {
  for (std::string_view line : absl::StrSplit(log, '\n')) {
    if (absl::StrContains(line, " -c ") &&
        absl::StrContains(line, "fs/fuse/ioctl.c")) {
      return std::string(line);
    }
  }
  return "";
}

TEST(ArchCompileLogTest, EachIsCompiledForItsArchitecture) {
  absl::btree_map<std::string, std::string> commands;
  for (std::string_view entry :
       absl::StrSplit(TestArgument("logs"), ' ', absl::SkipEmpty())) {
    std::pair<std::string, std::string> log =
        absl::StrSplit(entry, absl::MaxSplits('=', 1));
    ASSERT_OK_AND_ASSIGN(std::string text, ScriptReadFile(log.second));
    commands[log.first] = CommandOf(text);
  }
  EXPECT_THAT(
      commands,
      ElementsAre(Pair("arm64", HasSubstr("--target=aarch64-linux-gnu ")),
                  // kbuild names the little-endian target for both, and
                  // this option makes it big-endian.
                  Pair("mips", HasSubstr(" -EB ")),
                  Pair("x86_64", HasSubstr("--target=x86_64-linux-gnu "))));
}

}  // namespace
}  // namespace dcfs
