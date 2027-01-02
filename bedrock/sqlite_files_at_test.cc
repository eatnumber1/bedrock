// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// SqliteFilesAt: SQLite reaches the database's directory by the
// descriptor held, whatever has become of its path since.
//
// There is no proof, and none was tried: which files SQLite opens, checks and
// removes, and by what names, is in its unix VFS, over the kernel's
// directories.
#include "bedrock/sqlite_files_at.h"

#include <fcntl.h>
#include <sqlite3.h>
#include <sys/resource.h>
#include <sys/types.h>

#include <cerrno>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "absl/base/attributes.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/log/check.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/sqlite.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;

// A path named `name` in a fresh tmpfs directory of this test's, removed when
// the test program ends so nothing is left in /dev/shm.
std::string TestTmp(std::string_view name) {
  static const absl::NoDestructor<std::string> kBase([] {
    absl::StatusOr<std::string> made = MakeTmpfsDirectory("sqlite_files_at_");
    CHECK_OK(made);
    class Cleanup : public ::testing::EmptyTestEventListener {
     public:
      explicit Cleanup(std::string path) : path_(std::move(path)) {}
      void OnTestProgramEnd(const ::testing::UnitTest &) override {
        RemoveAll(path_);
      }

     private:
      std::string path_;
    };
    ::testing::UnitTest::GetInstance()->listeners().Append(new Cleanup(*made));
    return *std::move(made);
  }());
  return absl::StrCat(*kBase, "/", name);
}

constexpr mode_t kDirMode = 0700;
constexpr mode_t kFileMode = 0600;

// A new directory at `path`, held as a program holds its database's.
absl::StatusOr<FileDescriptor> MakeHeldDir(const std::string &path) {
  RETURN_IF_ERROR(BackingMkdirat(DirFd::kCwd, path, kDirMode));
  return BackingOpenat(DirFd::kCwd, path, O_RDONLY | O_DIRECTORY);
}

// A file of one byte at `path`.
absl::Status Put(const std::string &path) {
  ASSIGN_OR_RETURN(
      FileDescriptor fd,
      BackingOpenat(DirFd::kCwd, path, O_WRONLY | O_CREAT, kFileMode));
  return BackingWrite(fd, "x", 1).status();
}

bool Exists(const std::string &path) {
  return BackingFstatat(DirFd::kCwd, path, AT_SYMLINK_NOFOLLOW).ok();
}

// Opens the database at `path`, writes a row and reads it back.
absl::StatusOr<sqlite3::Connection> OpenAndWrite(const std::string &path) {
  ASSIGN_OR_RETURN(sqlite3::Connection db,
                   sqlite3::ConnectionFactory{.path = path}.Open());
  RETURN_IF_ERROR(db.Exec("CREATE TABLE IF NOT EXISTS t(x INTEGER)"));
  RETURN_IF_ERROR(db.Exec("INSERT INTO t VALUES (7)"));
  return db;
}

absl::StatusOr<int> CountRows(sqlite3::Connection &db) {
  ASSIGN_OR_RETURN(sqlite3::Statement * count,
                   db.Prepared("SELECT count(*) FROM t"));
  ASSIGN_OR_RETURN(bool row, count->Step());
  if (!row) return InternalErrorBuilder() << "no row";
  int n = count->Column<int>(0);
  RETURN_IF_ERROR(count->Reset());
  return n;
}

// The directory is renamed after it is held: SQLite's names, made from the
// old path, still reach its files there, the database's open, its -wal and
// -shm, and their removal at the last close. By path, every one would fail.
TEST(SqliteFilesAtTest, ReachesTheHeldDirectoryWhateverItsPath) {
  std::string dir = TestTmp("held");
  std::string moved = TestTmp("held_moved");
  ASSERT_OK_AND_ASSIGN(FileDescriptor held, MakeHeldDir(dir));
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<SqliteFilesAt> files,
                       SqliteFilesAt::Install(std::move(held), dir));
  ASSERT_THAT(BackingRenameat2(DirFd::kCwd, dir, DirFd::kCwd, moved, 0),
              IsOk());
  ASSERT_OK_AND_ASSIGN(sqlite3::Connection db,
                       OpenAndWrite(absl::StrCat(dir, "/c.db")));
  EXPECT_THAT(CountRows(db), IsOkAndHolds(1));
  EXPECT_TRUE(Exists(absl::StrCat(moved, "/c.db")));
  EXPECT_TRUE(Exists(absl::StrCat(moved, "/c.db-wal")));
  EXPECT_TRUE(Exists(absl::StrCat(moved, "/c.db-shm")));
  ASSERT_THAT(db.Close(), IsOk());
  EXPECT_TRUE(Exists(absl::StrCat(moved, "/c.db")));
  EXPECT_FALSE(Exists(absl::StrCat(moved, "/c.db-wal")));
  EXPECT_FALSE(Exists(absl::StrCat(moved, "/c.db-shm")));
  // SQLite's own calls are back: the old path leads nowhere.
  files.reset();
  EXPECT_THAT(
      sqlite3::ConnectionFactory{.path = absl::StrCat(dir, "/c.db")}.Open(),
      StatusIs(absl::StatusCode::kUnavailable));
}

// SQLite names a database by its canonical path: one opened through a
// symbolic link to the held directory is reached, if the directory was named
// canonically (by its descriptor's /proc link), and
// a name that is not canonical is caught, not left to go by path.
TEST(SqliteFilesAtTest, ReachesIsCheckedAgainstTheNameSQLiteKeeps) {
  std::string real = TestTmp("real_cache");
  std::string link = TestTmp("link_cache");
  ASSERT_OK_AND_ASSIGN(FileDescriptor held, MakeHeldDir(real));
  ASSERT_THAT(syscalls::symlink(real, link), IsOk());
  {
    ASSERT_OK_AND_ASSIGN(std::string canonical,
                         syscalls::readlink(ProcFdPath(held)));
    ASSERT_OK_AND_ASSIGN(std::unique_ptr<SqliteFilesAt> files,
                         SqliteFilesAt::Install(std::move(held), canonical));
    ASSERT_OK_AND_ASSIGN(sqlite3::Connection db,
                         OpenAndWrite(absl::StrCat(link, "/c.db")));
    EXPECT_THAT(SqliteFilesAt::Reaches(db), IsOk());
  }
  ASSERT_OK_AND_ASSIGN(
      FileDescriptor again,
      BackingOpenat(DirFd::kCwd, real, O_RDONLY | O_DIRECTORY));
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<SqliteFilesAt> files,
                       SqliteFilesAt::Install(std::move(again), link));
  ASSERT_OK_AND_ASSIGN(sqlite3::Connection db,
                       OpenAndWrite(absl::StrCat(link, "/c.db")));
  EXPECT_THAT(SqliteFilesAt::Reaches(db),
              StatusIs(absl::StatusCode::kFailedPrecondition,
                       testing::HasSubstr("real_cache/c.db")));
}

// With nothing installed, nothing is reached.
TEST(SqliteFilesAtTest, NothingInstalledReachesNothing) {
  ASSERT_OK_AND_ASSIGN(sqlite3::Connection db,
                       sqlite3::ConnectionFactory{.path = ":memory:"}.Open());
  EXPECT_THAT(SqliteFilesAt::Reaches(db),
              StatusIs(absl::StatusCode::kFailedPrecondition));
}

// Any other directory's files are SQLite's own business, by path.
TEST(SqliteFilesAtTest, AnotherDirectoryIsReachedByItsPath) {
  std::string dir = TestTmp("held_other");
  std::string other = TestTmp("not_held");
  ASSERT_OK_AND_ASSIGN(FileDescriptor held, MakeHeldDir(dir));
  ASSERT_THAT(BackingMkdirat(DirFd::kCwd, other, kDirMode), IsOk());
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<SqliteFilesAt> files,
                       SqliteFilesAt::Install(std::move(held), dir));
  // A name that only starts like the held directory's is another's.
  std::string lookalike = absl::StrCat(dir, "x");
  ASSERT_THAT(BackingMkdirat(DirFd::kCwd, lookalike, kDirMode), IsOk());
  for (const std::string &path :
       {absl::StrCat(other, "/o.db"), absl::StrCat(lookalike, "/o.db")}) {
    ASSERT_OK_AND_ASSIGN(sqlite3::Connection db, OpenAndWrite(path));
    EXPECT_THAT(CountRows(db), IsOkAndHolds(1));
    EXPECT_TRUE(Exists(path));
    ASSERT_THAT(db.Close(), IsOk());
  }
  EXPECT_FALSE(Exists(absl::StrCat(dir, "/o.db")));
}

// The table is the process's: one at a time.
TEST(SqliteFilesAtTest, OneAtATime) {
  ASSERT_OK_AND_ASSIGN(FileDescriptor first, MakeHeldDir(TestTmp("one")));
  ASSERT_OK_AND_ASSIGN(FileDescriptor second, MakeHeldDir(TestTmp("two")));
  ASSERT_OK_AND_ASSIGN(
      std::unique_ptr<SqliteFilesAt> files,
      SqliteFilesAt::Install(std::move(first), TestTmp("one")));
  EXPECT_THAT(SqliteFilesAt::Install(std::move(second), TestTmp("two")),
              StatusIs(absl::StatusCode::kFailedPrecondition));
}

// The unix VFS's own checks, through the calls SqliteFilesAt gives it: on a
// file of the held directory (SQLITE_ACCESS_READWRITE goes through access),
// and on names that are not one, which go to SQLite's own calls: the
// directory itself with a slash, and a file below it.
TEST(SqliteFilesAtTest, TheVfsChecksReachTheHeldDirectoryAndOnlyIt) {
  std::string dir = TestTmp("checked");
  ASSERT_OK_AND_ASSIGN(FileDescriptor held, MakeHeldDir(dir));
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<SqliteFilesAt> files,
                       SqliteFilesAt::Install(std::move(held), dir));
  ASSERT_THAT(Put(absl::StrCat(dir, "/f")), IsOk());
  ASSERT_THAT(BackingMkdirat(DirFd::kCwd, absl::StrCat(dir, "/sub"), kDirMode),
              IsOk());
  ASSERT_THAT(Put(absl::StrCat(dir, "/sub/g")), IsOk());
  sqlite3_vfs *vfs = sqlite3_vfs_find("unix");
  ASSERT_NE(vfs, nullptr);
  auto check = [vfs](const std::string &name, int flags) {
    int result = -1;
    EXPECT_EQ(vfs->xAccess(vfs, name.c_str(), flags, &result), SQLITE_OK);
    return result;
  };
  EXPECT_EQ(check(absl::StrCat(dir, "/f"), SQLITE_ACCESS_READWRITE), 1);
  EXPECT_EQ(check(absl::StrCat(dir, "/none"), SQLITE_ACCESS_READWRITE), 0);
  EXPECT_EQ(check(absl::StrCat(dir, "/"), SQLITE_ACCESS_EXISTS), 1);
  EXPECT_EQ(check(absl::StrCat(dir, "/sub/g"), SQLITE_ACCESS_EXISTS), 1);
  EXPECT_EQ(check(absl::StrCat(dir, "/sub"), SQLITE_ACCESS_READWRITE), 1);
  EXPECT_EQ(
      vfs->xDelete(vfs, absl::StrCat(dir, "/none").c_str(), /*syncDir=*/0),
      SQLITE_IOERR_DELETE_NOENT);
  // A file outside it is checked by its path.
  EXPECT_EQ(check(absl::StrCat(dir, "/sub/g"), SQLITE_ACCESS_READWRITE), 1);
  // Nor is a name that only ends or starts as one there does.
  EXPECT_EQ(check("/f", SQLITE_ACCESS_EXISTS), 0);
  EXPECT_EQ(check(absl::StrCat(dir, "f"), SQLITE_ACCESS_EXISTS), 0);
  // An open of a file there that fails (a directory where the database
  // would be) is SQLite's error.
  ASSERT_THAT(BackingMkdirat(DirFd::kCwd, absl::StrCat(dir, "/d.db"), kDirMode),
              IsOk());
  EXPECT_THAT(
      sqlite3::ConnectionFactory{.path = absl::StrCat(dir, "/d.db")}.Open(),
      testing::Not(IsOk()));
}

// The root directory can be the held one: its files are named "/NAME".
TEST(SqliteFilesAtTest, TheRootCanBeTheHeldDirectory) {
  ASSERT_OK_AND_ASSIGN(FileDescriptor root,
                       BackingOpenat(DirFd::kCwd, "/", O_RDONLY | O_DIRECTORY));
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<SqliteFilesAt> files,
                       SqliteFilesAt::Install(std::move(root), "/"));
  sqlite3_vfs *vfs = sqlite3_vfs_find("unix");
  ASSERT_NE(vfs, nullptr);
  int result = -1;
  EXPECT_EQ(vfs->xAccess(vfs, "/tmp", SQLITE_ACCESS_EXISTS, &result),
            SQLITE_OK);
  EXPECT_EQ(result, 1);
}

// Stands in for SQLite's unix VFS while it lives: `fake`, registered as the
// default under the name "unix", or nothing named "unix" if null. The real
// one is registered again, as the default, after.
class UnixVfsReplaced {
 public:
  explicit UnixVfsReplaced(
      sqlite3_vfs *absl_nullable fake ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : real_(sqlite3_vfs_find("unix")), fake_(fake) {
    if (real_ != nullptr) sqlite3_vfs_unregister(real_);
    if (fake_ != nullptr) sqlite3_vfs_register(fake_, /*makeDflt=*/1);
  }
  ~UnixVfsReplaced() {
    if (fake_ != nullptr) sqlite3_vfs_unregister(fake_);
    if (real_ != nullptr) sqlite3_vfs_register(real_, /*makeDflt=*/1);
  }
  UnixVfsReplaced(const UnixVfsReplaced &) = delete;
  UnixVfsReplaced &operator=(const UnixVfsReplaced &) = delete;
  UnixVfsReplaced(UnixVfsReplaced &&) = delete;
  UnixVfsReplaced &operator=(UnixVfsReplaced &&) = delete;

 private:
  // The real unix VFS, unregistered while this lives.
  sqlite3_vfs *absl_nullable real_;
  sqlite3_vfs *absl_nullable fake_;
};

// A copy of the real unix VFS whose system-call table is the given one.
// The callbacks take the call's name as `auto`: SQLite passes a C string.
sqlite3_vfs FakeUnix(const sqlite3_vfs &real, int version,
                     decltype(sqlite3_vfs::xGetSystemCall) get,
                     decltype(sqlite3_vfs::xSetSystemCall) set) {
  sqlite3_vfs fake = real;
  fake.iVersion = version;
  fake.xGetSystemCall = get;
  fake.xSetSystemCall = set;
  return fake;
}

// Each way SQLite's unix VFS can fail to give its system calls is an
// internal error, and leaves nothing installed: the next Install, on the
// real VFS, works.
TEST(SqliteFilesAtTest, AUnixVfsWithoutItsSystemCallsIsAnInternalError) {
  sqlite3_vfs *real = sqlite3_vfs_find("unix");
  ASSERT_NE(real, nullptr);
  {
    UnixVfsReplaced none(nullptr);
    ASSERT_OK_AND_ASSIGN(FileDescriptor held, MakeHeldDir(TestTmp("no_vfs")));
    EXPECT_THAT(SqliteFilesAt::Install(std::move(held), TestTmp("no_vfs")),
                StatusIs(absl::StatusCode::kInternal,
                         testing::HasSubstr("no unix VFS")));
  }
  // Version 2 of sqlite3_vfs has no xSetSystemCall.
  constexpr int kWithoutSystemCalls = 2;
  sqlite3_vfs old = FakeUnix(*real, kWithoutSystemCalls, nullptr, nullptr);
  // Every call is there but the one whose name is at its pAppData, if any, and
  // no replacement is taken.
  sqlite3_vfs refusing = FakeUnix(
      *real, real->iVersion,
      [](sqlite3_vfs *absl_nonnull fake, auto name) {
        return *static_cast<std::string *>(fake->pAppData) == name
                   ? nullptr
                   : reinterpret_cast<sqlite3_syscall_ptr>(
                         &sqlite3_libversion_number);
      },
      [](sqlite3_vfs *absl_nonnull, auto, sqlite3_syscall_ptr) {
        return SQLITE_NOTFOUND;
      });
  struct Case {
    sqlite3_vfs *absl_nonnull fake;
    std::string lacks = {};
    std::string says;
  };
  for (Case each : {
           Case{.fake = &old, .says = "no unix VFS with xSetSystemCall"},
           Case{.fake = &refusing, .says = "refused to replace its call open"},
           Case{.fake = &refusing, .lacks = "open", .says = "has no call open"},
           Case{.fake = &refusing,
                .lacks = "access",
                .says = "has no call access"},
           Case{.fake = &refusing, .lacks = "stat", .says = "has no call stat"},
           Case{.fake = &refusing,
                .lacks = "lstat",
                .says = "has no call lstat"},
           Case{.fake = &refusing,
                .lacks = "unlink",
                .says = "has no call unlink"},
           Case{.fake = &refusing,
                .lacks = "openDirectory",
                .says = "has no call openDirectory"},
       }) {
    each.fake->pAppData = &each.lacks;
    UnixVfsReplaced replaced(each.fake);
    ASSERT_OK_AND_ASSIGN(FileDescriptor held, MakeHeldDir(TestTmp(each.says)));
    EXPECT_THAT(
        SqliteFilesAt::Install(std::move(held), TestTmp(each.says)),
        StatusIs(absl::StatusCode::kInternal, testing::HasSubstr(each.says)));
  }
  ASSERT_OK_AND_ASSIGN(FileDescriptor held, MakeHeldDir(TestTmp("after")));
  EXPECT_THAT(SqliteFilesAt::Install(std::move(held), TestTmp("after")),
              IsOk());
}

// With no descriptor left (RLIMIT_NOFILE 0) a removal in the held directory,
// whose sync SQLite makes by opening the directory, is made, and the open that
// fails leaves it so (os_unix.c, unixDelete).
TEST(SqliteFilesAtTest,
     ADirectoryThatCannotBeOpenedForItsSyncLeavesTheRemoval) {
  std::string dir = TestTmp("no_fds");
  ASSERT_OK_AND_ASSIGN(FileDescriptor held, MakeHeldDir(dir));
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<SqliteFilesAt> files,
                       SqliteFilesAt::Install(std::move(held), dir));
  std::string name = absl::StrCat(dir, "/x.db-wal");
  ASSERT_THAT(Put(name), IsOk());
  sqlite3_vfs *vfs = sqlite3_vfs_find("unix");
  ASSERT_OK_AND_ASSIGN(struct rlimit before,
                       syscalls::getrlimit(RLIMIT_NOFILE));
  ASSERT_THAT(syscalls::setrlimit(RLIMIT_NOFILE,
                                  {.rlim_cur = 0, .rlim_max = before.rlim_max}),
              IsOk());
  int result = vfs->xDelete(vfs, name.c_str(), /*syncDir=*/1);
  EXPECT_THAT(syscalls::setrlimit(RLIMIT_NOFILE, before), IsOk());
  EXPECT_EQ(result, SQLITE_OK);
  EXPECT_FALSE(Exists(name));
}

}  // namespace
}  // namespace bedrock
