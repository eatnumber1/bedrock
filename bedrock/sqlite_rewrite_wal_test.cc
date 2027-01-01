// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// RewriteWal over the kernel: which file it writes to, and that it stops at a
// call that fails. What it does with the answers of its calls is proven
// (sqlite_proof/rewrite_wal_proof_test.cc). No proof: these are of the file's
// name and of what the kernel does with it. Tried: the proof, whose stand-ins
// make no text of a name.
#include "bedrock/sqlite_rewrite_wal.h"

#include <fcntl.h>
// SIGXFSZ and SIG_IGN are declared here, not in <csignal>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the declarations' header.
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <ctime>
#include <memory>
#include <string>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/sqlite.h"
#include "bedrock/sqlite_files_at.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::testing::Not;

constexpr mode_t kFileMode = 0600;

// With no "//" in its path, which SQLite would take out of its names.
absl::StatusOr<std::string> NewDirectory() {
  std::string parent = ::testing::TempDir();
  return MakeTempDirectory(absl::StripSuffix(parent, "/"), "rewrite_");
}

// The log is that of SQLite's own name for it, in the directory that is held,
// wherever that has gone. One that cannot be read or written is no success.
TEST(SqliteRewriteWalTest, WritesTheLogThatSqliteHasOrFails) {
  ASSERT_OK_AND_ASSIGN(std::string dir, NewDirectory());
  std::string moved = absl::StrCat(dir, "_moved");
  std::string database = absl::StrCat(dir, "/c.db");
  std::string log = absl::StrCat(moved, "/c.db-wal");
  ASSERT_OK_AND_ASSIGN(FileDescriptor held,
                       BackingOpenat(DirFd::kCwd, dir, O_RDONLY | O_DIRECTORY));
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<SqliteFilesAt> files,
                       SqliteFilesAt::Install(std::move(held), dir));
  ASSERT_THAT(BackingRenameat2(DirFd::kCwd, dir, DirFd::kCwd, moved, 0),
              IsOk());
  // There is no log yet.
  EXPECT_THAT(RewriteWal(database), IsOk());
  ASSERT_OK_AND_ASSIGN(sqlite3::Connection db,
                       sqlite3::ConnectionFactory{.path = database}.Open());
  ASSERT_THAT(db.Exec("CREATE TABLE t(x INTEGER)"), IsOk());
  ASSERT_OK_AND_ASSIGN(std::string before, ReadFileToString(log));
  ASSERT_FALSE(before.empty());
  constexpr struct timespec kTimes[2] = {{.tv_sec = 1, .tv_nsec = 0},
                                         {.tv_sec = 1, .tv_nsec = 0}};
  ASSERT_THAT(BackingUtimensat(DirFd::kCwd, log, kTimes, 0), IsOk());

  EXPECT_THAT(RewriteWal(database), IsOk());

  ASSERT_OK_AND_ASSIGN(struct stat written,
                       BackingFstatat(DirFd::kCwd, log, 0));
  EXPECT_NE(written.st_mtim.tv_sec, 1);
  ASSERT_OK_AND_ASSIGN(std::string after, ReadFileToString(log));
  EXPECT_TRUE(after == before);
  ASSERT_THAT(db.Close(), IsOk());

  // A pipe is opened, and not read at an offset.
  ASSERT_THAT(BackingMknodat(DirFd::kCwd, absl::StrCat(moved, "/pipe-wal"),
                             S_IFIFO | kFileMode, 0),
              IsOk());
  EXPECT_THAT(RewriteWal(absl::StrCat(dir, "/pipe")), Not(IsOk()));

  // While the limit is 0, no byte of a file may be written.
  ASSERT_THAT(WriteStringToFile(absl::StrCat(moved, "/full-wal"), "log"),
              IsOk());
  ASSERT_THAT(syscalls::sigaction(SIGXFSZ, SIG_IGN), IsOk());
  ASSERT_OK_AND_ASSIGN(struct rlimit limit, syscalls::getrlimit(RLIMIT_FSIZE));
  ASSERT_THAT(syscalls::setrlimit(RLIMIT_FSIZE,
                                  {.rlim_cur = 0, .rlim_max = limit.rlim_max}),
              IsOk());
  absl::Status rewritten = RewriteWal(absl::StrCat(dir, "/full"));
  ASSERT_THAT(syscalls::setrlimit(RLIMIT_FSIZE, limit), IsOk());
  EXPECT_THAT(rewritten, Not(IsOk()));
}

}  // namespace
}  // namespace bedrock
