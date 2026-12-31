// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The Debian trees have the shape host and guest builders rely on (TREES, the
// directories, space-separated; TEST_TREE is the one tests carry): no
// merged-usr links, which a consumer of a tree artifact gets expanded into
// copies (F1338 S0, M7), no documentation, and the loader where the wrappers
// call it. (Bazel itself refuses a tree with an absolute or dangling symlink:
// tree_links_test has the cases.) No proof: these are facts of the packages.
#include <sys/stat.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace dcfs {
namespace {

using ::testing::Contains;
using ::testing::Not;

TEST(TreeShapeTest, TheTreesAreShapedForTheirUsers) {
  std::vector<std::string> trees =
      absl::StrSplit(TestArgument("trees"), ' ', absl::SkipEmpty());
  ASSERT_FALSE(trees.empty());
  for (const std::string &name : trees) {
    SCOPED_TRACE(name);
    ASSERT_OK_AND_ASSIGN(std::vector<std::string> entries, ListTree(name));
    for (std::string_view absent :
         {"bin", "sbin", "lib", "lib64", "usr/share/doc", "usr/share/man"}) {
      EXPECT_THAT(entries, Not(Contains(absl::StrCat(name, "/", absent))));
    }
    ASSERT_OK_AND_ASSIGN(
        struct stat loader,
        syscalls::stat(absl::StrCat(
            name, "/usr/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2")));
    EXPECT_TRUE(S_ISREG(loader.st_mode));
  }
}

// Every guest test carries TEST_TREE in its runfiles, and an executor links and
// unlinks each file of it per test: with the kernel builds' tools in it (9,490
// files as staged) that took over a minute when an executor's disk was slow,
// and tests of a few seconds timed out.
TEST(TreeShapeTest, TheTreeOfTheTestsIsSmall) {
  // chosen: the tree has about 850 files and directories; a tool with its
  // libraries fits, a language's modules do not.
  constexpr size_t kMostEntries = 1000;
  ASSERT_OK_AND_ASSIGN(std::vector<std::string> entries,
                       ListTree(TestArgumentPath("test_tree")));
  EXPECT_FALSE(entries.empty());
  EXPECT_LE(entries.size(), kMostEntries);
}

}  // namespace
}  // namespace dcfs
