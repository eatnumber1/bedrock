// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "third_party/debian/dpkg_status.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "third_party/debian/tar_entries.h"

namespace dcfs {
namespace {

using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::HasSubstr;

TarEntry File(std::string_view name, std::string_view contents) {
  TarEntry entry;
  entry.name = std::string(name);
  entry.contents = contents;
  return entry;
}

TEST(DpkgStatusTest, ListsEachPackageAsInstalled) {
  TarEntry directory = File("./", "");
  directory.kind = TarKind::kDirectory;
  std::vector<TarEntry> entries = {
      directory,
      File("./control", "Package: a\nVersion: 1\nDescription: x\n more\n"),
      File("./md5sums", "0 usr/bin/a\n"),
      // Without a newline at its end, and named without a directory.
      File("control", "Package: b\nVersion: 2"),
  };
  ASSERT_OK_AND_ASSIGN(std::string tar, WriteTar(entries));
  EXPECT_THAT(DpkgStatus(tar, 2),
              IsOkAndHolds("Package: a\n"
                           "Status: install ok installed\n"
                           "Version: 1\nDescription: x\n more\n\n"
                           "Package: b\n"
                           "Status: install ok installed\n"
                           "Version: 2\n\n"));
}

TEST(DpkgStatusTest, RefusesPackagesThatItCannotList) {
  ASSERT_OK_AND_ASSIGN(
      std::string none,
      WriteTar(std::vector<TarEntry>{File("./md5sums", "0 usr/bin/a\n")}));
  EXPECT_THAT(DpkgStatus(none, 1),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("0 control files of 1 packages")));
  for (std::string_view control :
       {"", "Package: a", "Version: 1\nPackage: a"}) {
    ASSERT_OK_AND_ASSIGN(
        std::string tar,
        WriteTar(std::vector<TarEntry>{File("./control", control)}));
    EXPECT_THAT(DpkgStatus(tar, 1), StatusIs(absl::StatusCode::kInvalidArgument,
                                             HasSubstr("its package")))
        << control;
  }
}

}  // namespace
}  // namespace dcfs
