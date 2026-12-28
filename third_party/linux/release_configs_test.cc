// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// The .config of a release of releases.txt is that release's: the tarball and
// the patch are of one series, and the patch was applied. No proof: Kconfig,
// make and patch write the file, and bedrock/proof runs none of them.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "tools/script_test.h"

namespace dcfs {
namespace {

using ::testing::Contains;
using ::testing::Gt;
using ::testing::HasSubstr;
using ::testing::SizeIs;

TEST(ReleaseConfigsTest, EachIsOfItsReleaseAndHasFuseOverIoUring) {
  int checked = 0;
  for (std::string_view entry :
       absl::StrSplit(ScriptEnv("CONFIGS"), ' ', absl::SkipEmpty())) {
    std::pair<std::string, std::string> config =
        absl::StrSplit(entry, absl::MaxSplits('=', 1));
    const auto &[release, path] = config;
    SCOPED_TRACE(release);
    ASSERT_OK_AND_ASSIGN(std::string text, ScriptReadFile(path));
    // A kernel calls the first release of a series MAJOR.MINOR.0.
    std::vector<std::string_view> numbers = absl::StrSplit(release, '.');
    bool first = numbers.size() == 2;
    std::vector<std::string_view> lines = absl::StrSplit(text, '\n');
    ASSERT_THAT(lines, SizeIs(Gt(3)));
    EXPECT_THAT(lines[2], HasSubstr(absl::StrCat(" ", release,
                                                 first ? ".0" : "", " ")));
    EXPECT_THAT(lines, Contains("CONFIG_FUSE_IO_URING=y"));
    ++checked;
  }
  EXPECT_GE(checked, 2) << "a check that saw no release";
}

}  // namespace
}  // namespace dcfs
