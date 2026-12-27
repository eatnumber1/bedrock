// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest_files.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "test/qemu/cpio_newc.h"
#include "third_party/debian/tar_entries.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::Pair;

constexpr unsigned kDirectory = 040755;
constexpr unsigned kExecutable = 0100755;

TEST(GuestInputsArchiveTest, ADirectoryComesBeforeItsFiles) {
  std::string want;
  CpioAddEntry(&want, "in", kDirectory, "");
  CpioAddEntry(&want, "in/a", kDirectory, "");
  CpioAddEntry(&want, "in/a/b", kDirectory, "");
  CpioAddEntry(&want, "in/a/b/one", kExecutable, "1");
  CpioAddEntry(&want, "in/two", kExecutable, "2");
  CpioAddTrailer(&want);
  EXPECT_THAT(GuestInputsArchive({{"a/b/one", "1"}, {"two", "2"}}),
              IsOkAndHolds(want));
}

// Such an archive follows others that it must not change (modules.bzl).
TEST(GuestInputsArchiveTest, NoFilesMakeAnEmptyArchive) {
  std::string empty;
  CpioAddTrailer(&empty);
  EXPECT_THAT(GuestInputsArchive({}), IsOkAndHolds(empty));
}

TEST(GuestInputsArchiveTest, APathThatLeavesTheDirectoryIsRefused) {
  for (std::string_view path :
       {"", "/etc/passwd", "../x", "a//b", "a/.", "a/"}) {
    EXPECT_THAT(GuestInputsArchive({{std::string(path), ""}}),
                StatusIs(absl::StatusCode::kInvalidArgument,
                         HasSubstr(absl::StrCat("\"", path, "\""))));
  }
}

TarEntry Entry(std::string_view name, TarKind kind,
               std::string_view contents = "") {
  return {.name = std::string(name),
          .kind = kind,
          .contents = contents,
          .target = ""};
}

TEST(GuestOutputsTest, TheFilesAreThoseAskedFor) {
  ASSERT_OK_AND_ASSIGN(
      std::string tar,
      WriteTar(std::vector<TarEntry>{Entry("./", TarKind::kDirectory),
                                     Entry("./d/", TarKind::kDirectory),
                                     Entry("./d/one", TarKind::kFile, "1"),
                                     Entry("./two", TarKind::kFile, "")}));
  EXPECT_THAT(GuestOutputs(tar, {"d/one", "two"}),
              IsOkAndHolds(ElementsAre(Pair("d/one", "1"), Pair("two", ""))));
  EXPECT_THAT(GuestOutputs(tar, {"d/one", "three", "two"}),
              StatusIs(absl::StatusCode::kNotFound, HasSubstr("/out/three")));
  EXPECT_THAT(
      GuestOutputs(tar, {"d/one"}),
      StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("/out/two")));
}

TEST(GuestOutputsTest, ALinkIsRefused) {
  ASSERT_OK_AND_ASSIGN(
      std::string tar,
      WriteTar(std::vector<TarEntry>{Entry("./one", TarKind::kSymlink)}));
  EXPECT_THAT(GuestOutputs(tar, {"one"}),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("/out/one is a link")));
}

}  // namespace
}  // namespace dcfs
