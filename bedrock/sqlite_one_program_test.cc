// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Each other program here is a connection by SQLite's own VFS in this one: the
// kernel takes the two for different owners of the lock on the -shm, as it is
// one of an open file and SQLite's is one of the process (fs/locks.c).
//
// No proof: tried crux-llvm, which has neither SQLite nor the file system. It
// proves the locks (sqlite_proof/index_locks_proof_test.cc). That the threads
// share the index without a race is in sqlite_threads_test.cc.
#include "bedrock/sqlite_one_program.h"

#include <fcntl.h>
#include <sqlite3.h>
#include <sys/stat.h>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/cleanup/cleanup.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/ret_check.h"
#include "bedrock/sqlite.h"
#include "bedrock/sqlite_files_at.h"
#include "bedrock/status.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock::sqlite3 {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;

absl::StatusOr<int> Count(Connection &db, std::string_view table = "t") {
  ASSIGN_OR_RETURN(
      Statement count,
      Statement::Prepare(db, absl::StrCat("SELECT count(*) FROM ", table)));
  ASSIGN_OR_RETURN(bool row, count.Step());
  if (!row) return InternalErrorBuilder() << "no row";
  return count.Column<int>(0);
}

// Leaves the log, and the -shm, as a crash does.
absl::Status CloseAndLeaveTheLog(Connection connection) {
  RET_CHECK_EQ(sqlite3_db_config(connection.Get(),
                                 SQLITE_DBCONFIG_NO_CKPT_ON_CLOSE, 1, nullptr),
               SQLITE_OK);
  return connection.Close();
}

// As another program does, but for the ten seconds that SQLite sleeps between
// its tries.
absl::StatusOr<Connection> OpenWithoutWaits(ConnectionFactory factory) {
  sqlite3_vfs *absl_nullable unix = sqlite3_vfs_find("unix");
  if (unix == nullptr) return InternalErrorBuilder() << "no VFS";
  sqlite3_vfs vfs = *unix;
  vfs.zName = "without-waits";
  vfs.xSleep = [](sqlite3_vfs *absl_nonnull, int microseconds) {
    return microseconds;
  };
  if (sqlite3_vfs_register(&vfs, 0) != SQLITE_OK) {
    return InternalErrorBuilder() << "SQLite took no VFS";
  }
  absl::Cleanup unregister = [&] { sqlite3_vfs_unregister(&vfs); };
  factory.vfs_name = vfs.zName;
  return factory.Open();
}

class OneProgramDatabaseTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(directory_, MakeTmpfsDirectory("one_program_"));
    factory_.path = PathOf("a.db");
    ASSERT_OK_AND_ASSIGN(database_, OneProgramDatabase::Make(factory_));
  }
  void TearDown() override { RemoveAll(directory_); }

  std::string PathOf(std::string_view name) const {
    return absl::StrCat(directory_, "/", name);
  }

  std::string directory_;
  ConnectionFactory factory_;
  absl_nullable std::unique_ptr<OneProgramDatabase> database_;
};

TEST_F(OneProgramDatabaseTest, ConnectionsSeeEachOthersCommitsAndUseNoShm) {
  ASSERT_OK_AND_ASSIGN(Connection one, database_->Connect());
  ASSERT_OK_AND_ASSIGN(Connection other, database_->Connect());
  ASSERT_THAT(one.ExecScript("CREATE TABLE t (k); INSERT INTO t VALUES (1)"),
              IsOk());
  EXPECT_THAT(Count(other), IsOkAndHolds(1));
  ASSERT_THAT(other.Exec("INSERT INTO t VALUES (2)"), IsOk());
  EXPECT_THAT(Count(one), IsOkAndHolds(2));
  ASSERT_OK_AND_ASSIGN(struct stat index,
                       BackingFstatat(DirFd::kCwd, PathOf("a.db-shm")));
  EXPECT_EQ(index.st_size, 0);
}

TEST_F(OneProgramDatabaseTest, AnotherProgramIsKeptOutWhileItIsOpen) {
  ASSERT_OK_AND_ASSIGN(Connection ours, database_->Connect());
  ASSERT_THAT(ours.Exec("CREATE TABLE t (k)"), IsOk());
  EXPECT_THAT(GetSqliteCodeFromStatus(OpenWithoutWaits(factory_).status()),
              IsOkAndHolds(SQLITE_PROTOCOL));
  ConnectionFactory only_user = factory_;
  only_user.only_user = true;
  EXPECT_THAT(only_user.Open(), StatusIs(absl::StatusCode::kUnavailable));
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<OneProgramDatabase> again,
                       OneProgramDatabase::Make(factory_));
  EXPECT_THAT(again->Connect(), StatusIs(absl::StatusCode::kUnavailable));
  // And it has done no harm.
  EXPECT_THAT(Count(ours), IsOkAndHolds(0));
}

TEST_F(OneProgramDatabaseTest, IsUnavailableIfAnotherProgramWasFirst) {
  ConnectionFactory factory_of_ours = factory_;
  for (bool only_user : {false, true}) {
    SCOPED_TRACE(only_user);
    factory_.only_user = only_user;
    ASSERT_OK_AND_ASSIGN(Connection theirs, factory_.Open());
    ASSERT_THAT(theirs.Exec("CREATE TABLE IF NOT EXISTS t (k)"), IsOk());
    // The kernel drops each lock of a process on a file when that process
    // closes a descriptor of it, so a try that closes one lets the next in.
    for (int i = 0; i < 2; ++i) {
      ASSERT_OK_AND_ASSIGN(std::unique_ptr<OneProgramDatabase> another,
                           OneProgramDatabase::Make(factory_of_ours));
      EXPECT_THAT(another->Connect(), StatusIs(absl::StatusCode::kUnavailable));
      EXPECT_THAT(database_->Connect(),
                  StatusIs(absl::StatusCode::kUnavailable));
    }
    EXPECT_THAT(Count(theirs), IsOkAndHolds(0));
    ASSERT_THAT(theirs.Close(), IsOk());
    EXPECT_THAT(database_->Connect(), IsOk());
  }
}

// What a failed try of one database leaves open, that of another does not
// close: then the next try would get in. It is closed by the first try after
// SQLite has removed the file.
TEST_F(OneProgramDatabaseTest, EachDatabaseIsUnavailableAfterATryOfAnother) {
  ConnectionFactory second = {.path = PathOf("b.db")};
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<OneProgramDatabase> other,
                       OneProgramDatabase::Make(second));
  std::vector<size_t> descriptors;
  for (int i = 0; i < 2; ++i) {
    ASSERT_OK_AND_ASSIGN(Connection theirs, factory_.Open());
    ASSERT_THAT(theirs.Exec("CREATE TABLE IF NOT EXISTS t (k)"), IsOk());
    ASSERT_OK_AND_ASSIGN(Connection theirs_too, second.Open());
    ASSERT_THAT(theirs_too.Exec("CREATE TABLE IF NOT EXISTS t (k)"), IsOk());
    for (OneProgramDatabase *database :
         {database_.get(), other.get(), database_.get(), other.get()}) {
      EXPECT_THAT(database->Connect(),
                  StatusIs(absl::StatusCode::kUnavailable));
    }
    ASSERT_THAT(theirs.Close(), IsOk());
    ASSERT_THAT(theirs_too.Close(), IsOk());
    ASSERT_OK_AND_ASSIGN(std::vector<std::string> open,
                         ListDirectory("/proc/self/fd"));
    descriptors.push_back(open.size());
  }
  EXPECT_EQ(descriptors.front(), descriptors.back());
}

// An index that was kept would hide what the other program wrote.
TEST_F(OneProgramDatabaseTest, SeesWhatAnotherProgramWroteInBetween) {
  ASSERT_OK_AND_ASSIGN(Connection ours, database_->Connect());
  ASSERT_THAT(ours.ExecScript("CREATE TABLE t (k); INSERT INTO t VALUES (1)"),
              IsOk());
  ASSERT_THAT(CloseAndLeaveTheLog(std::move(ours)), IsOk());
  ASSERT_OK_AND_ASSIGN(Connection theirs, factory_.Open());
  ASSERT_THAT(theirs.Exec("INSERT INTO t VALUES (2)"), IsOk());
  ASSERT_THAT(CloseAndLeaveTheLog(std::move(theirs)), IsOk());
  ASSERT_OK_AND_ASSIGN(Connection ours_again, database_->Connect());
  EXPECT_THAT(Count(ours_again), IsOkAndHolds(2));
}

TEST_F(OneProgramDatabaseTest, AnAttachedDatabaseHasItsOwnIndex) {
  ConnectionFactory second = {.path = PathOf("b.db")};
  ASSERT_OK_AND_ASSIGN(Connection theirs, second.Open());
  ASSERT_THAT(theirs.Exec("CREATE TABLE in_b (k)"), IsOk());
  ASSERT_OK_AND_ASSIGN(Connection ours, database_->Connect());
  ASSERT_THAT(ours.Exec("CREATE TABLE t (k)"), IsOk());
  ASSERT_THAT(ours.Exec(absl::StrCat("ATTACH '", second.path, "' AS b")),
              IsOk());
  ASSERT_THAT(ours.Exec("INSERT INTO b.in_b VALUES (1)"), IsOk());
  ASSERT_THAT(ours.Exec("INSERT INTO t VALUES (1)"), IsOk());
  EXPECT_THAT(Count(theirs, "in_b"), IsOkAndHolds(1));
  ASSERT_THAT(theirs.Exec("INSERT INTO in_b VALUES (2)"), IsOk());
  EXPECT_THAT(Count(ours, "b.in_b"), IsOkAndHolds(2));
  EXPECT_THAT(Count(ours), IsOkAndHolds(1));
}

// Its -shm is made, and removed, where SQLite's own files are.
TEST_F(OneProgramDatabaseTest, ReachesTheDirectoryOfSqliteFilesAt) {
  std::string held = PathOf("held");
  std::string moved = PathOf("moved");
  ASSERT_THAT(BackingMkdirat(DirFd::kCwd, held, S_IRWXU), IsOk());
  ASSERT_OK_AND_ASSIGN(
      FileDescriptor directory,
      BackingOpenat(DirFd::kCwd, held, O_RDONLY | O_DIRECTORY));
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<SqliteFilesAt> files,
                       SqliteFilesAt::Install(std::move(directory), held));
  ASSERT_OK_AND_ASSIGN(
      std::unique_ptr<OneProgramDatabase> database,
      OneProgramDatabase::Make({.path = absl::StrCat(held, "/c.db")}));
  ASSERT_THAT(BackingRenameat2(DirFd::kCwd, held, DirFd::kCwd, moved, 0),
              IsOk());
  ASSERT_OK_AND_ASSIGN(Connection db, database->Connect());
  ASSERT_THAT(db.Exec("CREATE TABLE t (k)"), IsOk());
  std::string index = absl::StrCat(moved, "/c.db-shm");
  EXPECT_THAT(BackingFstatat(DirFd::kCwd, index), IsOk());
  ASSERT_THAT(db.Close(), IsOk());
  EXPECT_THAT(BackingFstatat(DirFd::kCwd, index),
              StatusIs(absl::StatusCode::kNotFound));
}

TEST_F(OneProgramDatabaseTest, TakesNoFactoryThatSaysWhoUsesIt) {
  for (const ConnectionFactory &factory : {
           ConnectionFactory{.path = factory_.path, .only_user = true},
           ConnectionFactory{.path = factory_.path, .only_look = true},
           ConnectionFactory{.path = factory_.path, .vfs_name = "unix"},
           ConnectionFactory{.path = factory_.path,
                             .flags = factory_.flags | SQLITE_OPEN_URI},
       }) {
    EXPECT_THAT(OneProgramDatabase::Make(factory),
                StatusIs(absl::StatusCode::kInvalidArgument));
  }
}

TEST_F(OneProgramDatabaseTest, SaysWhyItHasNoConnection) {
  // Longer than any that SQLite takes.
  constexpr size_t kTooLong = 5000;
  EXPECT_THAT(
      GetSqliteCodeFromStatus(
          OneProgramDatabase::Make({.path = PathOf(std::string(kTooLong, 'x'))})
              .status()),
      IsOkAndHolds(SQLITE_CANTOPEN));
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<OneProgramDatabase> nowhere,
                       OneProgramDatabase::Make({.path = PathOf("no/a.db")}));
  EXPECT_THAT(GetSqliteCodeFromStatus(nowhere->Connect().status()),
              IsOkAndHolds(SQLITE_CANTOPEN));
  ASSERT_THAT(BackingMkdirat(DirFd::kCwd, PathOf("a.db-shm"), S_IRWXU), IsOk());
  ASSERT_OK_AND_ASSIGN(Connection ours, database_->Connect());
  EXPECT_THAT(GetSqliteCodeFromStatus(ours.Exec("CREATE TABLE t (k)")),
              IsOkAndHolds(SQLITE_CANTOPEN));
}

// SQLite's "unix" for as long as it lives, but a database's file is gone once
// its log is open: until then SQLite itself looks for it.
class UnlinkingVfs {
 public:
  explicit UnlinkingVfs(sqlite3_vfs &unix) : vfs_(unix) {
    unix_ = &unix;
    vfs_.xOpen = [](sqlite3_vfs *absl_nonnull, auto name,
                    sqlite3_file *absl_nonnull file, int flags,
                    int *absl_nullable out_flags) {
      int code = unix_->xOpen(unix_, name, file, flags, out_flags);
      if ((flags & SQLITE_OPEN_WAL) != 0) {
        EXPECT_THAT(
            BackingUnlinkat(DirFd::kCwd, absl::StripSuffix(name, "-wal"), 0),
            IsOk());
      }
      return code;
    };
    // The default is the first that is found by its name.
    EXPECT_EQ(sqlite3_vfs_register(&vfs_, /*makeDflt=*/1), SQLITE_OK);
  }
  UnlinkingVfs(const UnlinkingVfs &) = delete;
  UnlinkingVfs &operator=(const UnlinkingVfs &) = delete;
  UnlinkingVfs(UnlinkingVfs &&) = delete;
  UnlinkingVfs &operator=(UnlinkingVfs &&) = delete;
  ~UnlinkingVfs() {
    EXPECT_EQ(sqlite3_vfs_unregister(&vfs_), SQLITE_OK);
    EXPECT_EQ(sqlite3_vfs_register(unix_, /*makeDflt=*/1), SQLITE_OK);
  }

 private:
  static inline sqlite3_vfs *absl_nullable unix_ = nullptr;

  sqlite3_vfs vfs_;
};

TEST_F(OneProgramDatabaseTest, SaysThatItsFileIsGone) {
  ASSERT_OK_AND_ASSIGN(Connection first, factory_.Open());
  ASSERT_THAT(first.Exec("CREATE TABLE t (k)"), IsOk());
  ASSERT_THAT(first.Close(), IsOk());
  sqlite3_vfs *absl_nullable unix = sqlite3_vfs_find("unix");
  ASSERT_NE(unix, nullptr);
  UnlinkingVfs unlinking(*unix);
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<OneProgramDatabase> database,
                       OneProgramDatabase::Make(factory_));
  EXPECT_THAT(GetSqliteCodeFromStatus(database->Connect().status()),
              IsOkAndHolds(SQLITE_IOERR_FSTAT));
}

// SQLite's "unix" for as long as it lives, but the next sync of a log can be
// made to fail. The one after it says OK, as Linux does to who was not told.
class LogSyncs {
 public:
  explicit LogSyncs(sqlite3_vfs &unix) : vfs_(unix) {
    unix_ = &unix;
    fails_next_ = false;
    count_ = 0;
    vfs_.xOpen = [](sqlite3_vfs *absl_nonnull, auto name,
                    sqlite3_file *absl_nonnull file, int flags,
                    int *absl_nullable out_flags) {
      int code = unix_->xOpen(unix_, name, file, flags, out_flags);
      if (code == SQLITE_OK && (flags & SQLITE_OPEN_WAL) != 0) {
        of_unix_ = file->pMethods;
        of_log_ = *of_unix_;
        of_log_.xSync = Sync;
        file->pMethods = &of_log_;
      }
      return code;
    };
    EXPECT_EQ(sqlite3_vfs_register(&vfs_, /*makeDflt=*/1), SQLITE_OK);
  }
  LogSyncs(const LogSyncs &) = delete;
  LogSyncs &operator=(const LogSyncs &) = delete;
  LogSyncs(LogSyncs &&) = delete;
  LogSyncs &operator=(LogSyncs &&) = delete;
  ~LogSyncs() {
    EXPECT_EQ(sqlite3_vfs_unregister(&vfs_), SQLITE_OK);
    EXPECT_EQ(sqlite3_vfs_register(unix_, /*makeDflt=*/1), SQLITE_OK);
  }

  static void FailNext() { fails_next_ = true; }
  static int Count() { return count_; }

 private:
  static int Sync(sqlite3_file *absl_nonnull file, int flags) {
    ++count_;
    if (std::exchange(fails_next_, false)) return SQLITE_IOERR_FSYNC;
    return of_unix_->xSync(file, flags);
  }

  static inline sqlite3_vfs *absl_nullable unix_ = nullptr;
  static inline const sqlite3_io_methods *absl_nullable of_unix_ = nullptr;
  static inline sqlite3_io_methods of_log_ = {};
  static inline bool fails_next_ = false;
  static inline int count_ = 0;

  sqlite3_vfs vfs_;
};

absl::Status InsertDurably(Connection &db) {
  return db.Transaction([&] { return db.Exec("INSERT INTO t VALUES (1)"); },
                        Durability::kSync);
}

// That none is OK after one that failed is proved
// (sqlite_proof/log_syncs_proof_test.cc). Here each way in which SQLite syncs
// the log comes to that: of a connection that was open before and of one that
// is made after it, and not of another database.
TEST_F(OneProgramDatabaseTest, AFailedSyncOfTheLogIsFinalForEachConnection) {
  sqlite3_vfs *absl_nullable unix = sqlite3_vfs_find("unix");
  ASSERT_NE(unix, nullptr);
  LogSyncs in_place_of_unix(*unix);
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<OneProgramDatabase> database,
                       OneProgramDatabase::Make(factory_));
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<OneProgramDatabase> another,
                       OneProgramDatabase::Make({.path = PathOf("b.db")}));
  ASSERT_OK_AND_ASSIGN(Connection of_another, another->Connect());
  ASSERT_THAT(of_another.Exec("CREATE TABLE t (k)"), IsOk());
  {
    ASSERT_OK_AND_ASSIGN(Connection failing, database->Connect());
    ASSERT_THAT(failing.Exec("CREATE TABLE t (k)"), IsOk());
    std::vector<Connection> others;
    for (int i = 0; i < 2; ++i) {
      ASSERT_OK_AND_ASSIGN(Connection before, database->Connect());
      ASSERT_THAT(Count(before), IsOkAndHolds(0));
      others.push_back(std::move(before));
    }
    LogSyncs::FailNext();
    EXPECT_THAT(GetSqliteCodeFromStatus(InsertDurably(failing)),
                IsOkAndHolds(SQLITE_IOERR_FSYNC));
    for (int i = 0; i < 2; ++i) {
      ASSERT_OK_AND_ASSIGN(Connection after, database->Connect());
      others.push_back(std::move(after));
    }
    int count = LogSyncs::Count();
    for (size_t i = 0; i < others.size(); ++i) {
      SCOPED_TRACE(i);
      EXPECT_THAT(GetSqliteCodeFromStatus(i % 2 == 0 ? InsertDurably(others[i])
                                                     : others[i].Checkpoint()),
                  IsOkAndHolds(SQLITE_IOERR_FSYNC));
    }
    EXPECT_EQ(LogSyncs::Count(), count);
  }
  // The close of the last one has not copied the log and removed it.
  ASSERT_OK_AND_ASSIGN(struct stat log,
                       BackingFstatat(DirFd::kCwd, PathOf("a.db-wal")));
  EXPECT_GT(log.st_size, 0);
  ASSERT_OK_AND_ASSIGN(Connection again, database->Connect());
  EXPECT_THAT(GetSqliteCodeFromStatus(InsertDurably(again)),
              IsOkAndHolds(SQLITE_IOERR_FSYNC));
  EXPECT_THAT(InsertDurably(of_another), IsOk());
  EXPECT_THAT(of_another.Checkpoint(), IsOk());
}

TEST_F(OneProgramDatabaseTest, NeedsTheVfsOfUnix) {
  sqlite3_vfs *absl_nullable unix = sqlite3_vfs_find("unix");
  ASSERT_NE(unix, nullptr);
  ASSERT_EQ(sqlite3_vfs_unregister(unix), SQLITE_OK);
  absl::Cleanup back = [&] { sqlite3_vfs_register(unix, /*makeDflt=*/1); };
  EXPECT_THAT(OneProgramDatabase::Make(factory_),
              StatusIs(absl::StatusCode::kInternal));
}

}  // namespace
}  // namespace bedrock::sqlite3
