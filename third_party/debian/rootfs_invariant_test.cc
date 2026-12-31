// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The real image ($IMAGE) holds each file of the tar it was made from ($TAR),
// as that file's header has it, whoever ran the action that made it, and the
// features of the checked-in mke2fs.conf (README.md, "Ownership").
//
// No proof: the image is what Debian's mke2fs and debugfs write.
#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/test_argument.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "third_party/debian/image_inodes.h"
#include "third_party/debian/rootfs_expectation.h"
#include "third_party/debian/tar_entries.h"
#include "tools/script_test.h"

namespace dcfs {
namespace {

using ::testing::Gt;
using ::testing::IsEmpty;
using ::testing::IsSupersetOf;
using ::testing::SizeIs;

TEST(RootfsInvariantTest, TheImageIsAsTheTarSays) {
  ASSERT_OK_AND_ASSIGN(std::string tar,
                       ScriptReadFile(TestArgumentPath("tar")));
  ASSERT_OK_AND_ASSIGN(std::vector<TarEntry> entries, ReadTar(tar));
  ASSERT_OK_AND_ASSIGN(RootfsExpectation expected, ExpectedOf(entries));
  std::vector<std::string> paths;
  paths.reserve(expected.inodes.size());
  for (const auto &[path, inode] : expected.inodes) paths.push_back(path);
  // Fewer is a tar that was not understood.
  constexpr size_t kFewestPaths = 7000;
  ASSERT_THAT(paths, SizeIs(Gt(kFewestPaths)));
  using Inodes = absl::btree_map<std::string, ImageInode>;
  ASSERT_OK_AND_ASSIGN(Inodes inodes,
                       ImageInodes(TestArgumentPath("debugfs"),
                                   TestArgumentPath("image"), paths));
  EXPECT_THAT(Differences(expected, inodes), IsEmpty());

  absl::btree_map<uint32_t, std::vector<std::string>> names;
  for (const auto &[path, inode] : inodes) {
    if (inode.type != "directory") names[inode.number].push_back(path);
  }
  absl::btree_set<std::vector<std::string>> hard_links;
  for (const auto &[number, paths_of_it] : names) {
    if (paths_of_it.size() > 1) hard_links.insert(paths_of_it);
  }
  EXPECT_EQ(hard_links, expected.hard_links);

  // The two that a builder without privilege loses.
  EXPECT_EQ(inodes["usr/bin/mount"].mode, 04755);
  constexpr gid_t kShadow = 42;
  EXPECT_TRUE(absl::c_any_of(
      inodes, [](const auto &inode) { return inode.second.gid == kShadow; }));
}

// Two that the profile of a machine's own mke2fs.conf can lack.
TEST(RootfsInvariantTest, TheImageHasTheFeaturesOfTheCheckedInProfile) {
  ASSERT_OK_AND_ASSIGN(
      ScriptOutcome superblock,
      RunScript(TestArgumentPath("debugfs"),
                {"-R", "show_super_stats -h", TestArgumentPath("image")}));
  ASSERT_EQ(superblock.exit_code, 0) << superblock.output;
  std::vector<std::string> features;
  for (std::string_view line : absl::StrSplit(superblock.output, '\n')) {
    if (absl::ConsumePrefix(&line, "Filesystem features:")) {
      features = absl::StrSplit(line, ' ', absl::SkipEmpty());
    }
  }
  EXPECT_THAT(features, IsSupersetOf({"metadata_csum_seed", "orphan_file"}));
}

}  // namespace
}  // namespace dcfs
