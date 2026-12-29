// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Host test of MakeTmpfsDirectory and ScopedTmpfsDirectory (files.h).
// No proof: tried none; verifying TMPFS_MAGIC via fstatfs(2) and recursive
// removal on /dev/shm exercises the real kernel filesystems.
#include <fcntl.h>
#include <linux/magic.h>
#include <sys/statfs.h>

#include <cstdint>
#include <string>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;
using ::testing::HasSubstr;

// MakeTmpfsDirectory puts a directory on tmpfs (/dev/shm) and fails plainly
// when the parent is missing or on a non-tmpfs filesystem (never falls back to
// disk); ScopedTmpfsDirectory removes its tree on destruction and move-assign.
// No proof: tried crux-llvm, which cannot run fstatfs(2) on /dev/shm or disk.
TEST(TmpfsDirectoryTest, CreatesOnTmpfsCleansUpAndRefusesDiskOrMissing) {
  std::string first_path;
  std::string second_path;
  {
    ASSERT_OK_AND_ASSIGN(ScopedTmpfsDirectory first,
                         ScopedTmpfsDirectory::Create("tmpfs_test_"));
    first_path = std::string(first.path());
    ASSERT_OK_AND_ASSIGN(
        FileDescriptor fd,
        BackingOpenat(DirFd::kCwd, first_path, O_RDONLY | O_DIRECTORY));
    ASSERT_OK_AND_ASSIGN(struct statfs fs, BackingFstatfs(fd));
    EXPECT_EQ(static_cast<uint64_t>(fs.f_type), TMPFS_MAGIC);

    std::string child = first.Child("probe");
    ASSERT_THAT(WriteStringToFile(child, "data"), IsOk());

    ASSERT_OK_AND_ASSIGN(ScopedTmpfsDirectory second,
                         ScopedTmpfsDirectory::Create("tmpfs_test_"));
    second_path = std::string(second.path());
    ScopedTmpfsDirectory moved(std::move(first));
    {
      ScopedTmpfsDirectory incoming(std::move(second));
      moved = std::move(incoming);
    }
    // `incoming` took `first_path` and removed it (with its child) at scope
    // exit.
    EXPECT_THAT(BackingFstatat(DirFd::kCwd, first_path),
                StatusIs(absl::StatusCode::kNotFound));
    // Default-constructed instance destroys cleanly.
    ScopedTmpfsDirectory empty;
    EXPECT_TRUE(empty.path().empty());
  }
  EXPECT_THAT(BackingFstatat(DirFd::kCwd, second_path),
              StatusIs(absl::StatusCode::kNotFound));

  // Missing parent fails plainly.
  EXPECT_THAT(MakeTmpfsDirectory("tmpfs_test_", "/no/such/tmpfs_parent"),
              StatusIs(absl::StatusCode::kNotFound));

  // Non-tmpfs parent (/proc is procfs, never tmpfs) fails by filesystem type
  // rather than a failing mkdir(2), and never falls back to disk.
  EXPECT_THAT(MakeTmpfsDirectory("tmpfs_test_", "/proc"),
              StatusIs(absl::StatusCode::kFailedPrecondition,
                       HasSubstr("not a tmpfs")));
}

}  // namespace
}  // namespace bedrock
