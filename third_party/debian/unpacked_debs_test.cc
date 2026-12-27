// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "third_party/debian/unpacked_debs.h"

#include <fcntl.h>
#include <sys/types.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "third_party/debian/tar_entries.h"
#include "tools/script_test.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;

// Permissions of an entry.
constexpr mode_t kText = 0644;
constexpr mode_t kProgram = 0755;

TarEntry File(std::string name, std::string_view contents, mode_t mode) {
  return {.name = std::move(name),
          .kind = TarKind::kFile,
          .mode = mode,
          .uid = 0,
          .gid = 0,
          .mtime = 1,
          .contents = contents,
          .target = ""};
}

TarEntry Named(std::string name, TarKind kind, std::string target,
               mode_t mode = kProgram) {
  TarEntry entry = File(std::move(name), "", mode);
  entry.kind = kind;
  entry.target = std::move(target);
  return entry;
}

class UnpackDebsTest : public testing::Test {
 protected:
  void SetUp() override {
    const auto *info = testing::UnitTest::GetInstance()->current_test_info();
    ASSERT_OK_AND_ASSIGN(directory_, ScriptNewDirectory(info->name()));
    ASSERT_THAT(MakeDirectory(Out("")), IsOk());
  }
  std::string Out(std::string_view path) const {
    return absl::StrCat(directory_, "/out/", path);
  }
  // The next package.
  void Package(const std::vector<TarEntry> &entries) {
    ASSERT_OK_AND_ASSIGN(std::string tar, WriteTar(entries));
    tars_.push_back(absl::StrCat(directory_, "/", tars_.size(), ".tar"));
    ASSERT_THAT(WriteStringToFile(tars_.back(), tar), IsOk());
  }
  absl::Status Unpack(const std::vector<std::string> &exclude = {}) {
    return UnpackDebs(tars_, exclude, Out(""));
  }
  mode_t ModeOf(std::string_view path) {
    constexpr mode_t kPermissions = 07777;
    absl::StatusOr<struct stat> attributes =
        BackingFstatat(DirFd::kCwd, Out(path), AT_SYMLINK_NOFOLLOW);
    EXPECT_THAT(attributes, IsOk());
    return attributes.ok() ? attributes->st_mode & kPermissions : 0;
  }

  std::string directory_;
  std::vector<std::string> tars_;
};

TEST_F(UnpackDebsTest, ALaterPackageIsOverAnEarlierOne) {
  Package({Named("./", TarKind::kDirectory, ""),
           Named("./usr/", TarKind::kDirectory, ""),
           File("./usr/a", "first", kText), File("./usr/b", "kept", kText)});
  Package({Named("./usr/", TarKind::kDirectory, ""),
           File("./usr/a", "second", kText),
           Named("./usr/c", TarKind::kHardLink, "./usr/a"),
           Named("./usr/d", TarKind::kSymlink, "b")});
  ASSERT_THAT(Unpack(), IsOk());
  EXPECT_THAT(ListTree(directory_ + "/out"),
              IsOkAndHolds(ElementsAre(Out("usr"), Out("usr/a"), Out("usr/b"),
                                       Out("usr/c"), Out("usr/d"))));
  EXPECT_THAT(ReadFileToString(Out("usr/a")), IsOkAndHolds("second"));
  EXPECT_THAT(ReadFileToString(Out("usr/c")), IsOkAndHolds("second"));
  EXPECT_THAT(ReadFileToString(Out("usr/d")), IsOkAndHolds("kept"));
}

TEST_F(UnpackDebsTest, LeavesOutWhatIsExcludedAndNothingLikeIt) {
  Package({Named("./bin", TarKind::kSymlink, "usr/bin"),
           Named("./usr/share/doc/", TarKind::kDirectory, ""),
           File("./usr/share/doc/a", "", kText),
           File("./usr/share/doc-base", "", kText),
           File("./usr/bin/b", "", kProgram)});
  ASSERT_THAT(Unpack({"bin", "usr/share/doc"}), IsOk());
  EXPECT_THAT(
      ListTree(directory_ + "/out"),
      IsOkAndHolds(ElementsAre(Out("usr"), Out("usr/bin"), Out("usr/bin/b"),
                               Out("usr/share"), Out("usr/share/doc-base"))));
}

// Bazel, which is not root, has to read and remove all of it.
TEST_F(UnpackDebsTest, TheCallerCanUseEveryFile) {
  constexpr mode_t kSetIdProgram = 04511;
  constexpr mode_t kGroupReads = 0040;
  Package({Named("./d/", TarKind::kDirectory, "", 0),
           File("./d/program", "", kSetIdProgram),
           File("./d/secret", "", kGroupReads)});
  ASSERT_THAT(Unpack(), IsOk());
  EXPECT_EQ(ModeOf("d"), 0700);
  EXPECT_EQ(ModeOf("d/program"), 0711);
  EXPECT_EQ(ModeOf("d/secret"), 0640);
}

TEST_F(UnpackDebsTest, AnErrorNamesThePackage) {
  Package({File("./a", "", kText)});
  ASSERT_THAT(WriteStringToFile(tars_[0], "no tar"), IsOk());
  EXPECT_THAT(Unpack(), StatusIs(absl::StatusCode::kInvalidArgument,
                                 AllOf(HasSubstr("0.tar"), HasSubstr("tar"))));
}

}  // namespace
}  // namespace dcfs
