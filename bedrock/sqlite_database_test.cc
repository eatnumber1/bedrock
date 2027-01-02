// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: each claim is about what SQLite shows to one
// connection of what another does, which is SQLite's own code with its files,
// or about threads. crux-llvm runs neither the calls of the kernel nor two
// threads.
#include "bedrock/sqlite_database.h"

// SIGXFSZ and SIG_IGN are declared here, not in <csignal>.
// NOLINTNEXTLINE(modernize-deprecated-headers)
#include <signal.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/types.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <future>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/thread_annotations.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/cpu_set.h"
#include "bedrock/fd.h"
#include "bedrock/not_held.h"
#include "bedrock/sqlite.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "sqlite3.h"

namespace bedrock::sqlite3 {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::Not;

// A snapshot stays where it is read.
static_assert(!std::is_copy_constructible_v<Snapshot>);
static_assert(!std::is_move_constructible_v<Snapshot>);
static_assert(!std::is_constructible_v<Snapshot, Connection &>);
static_assert(!std::is_move_constructible_v<Transaction>);
static_assert(!std::is_constructible_v<Transaction, Connection &>);

// The sum of t's rows.
absl::StatusOr<int64_t> Sum(const Snapshot &snapshot) {
  ASSIGN_OR_RETURN(Statement * sum,
                   snapshot.Prepared("SELECT coalesce(sum(v), 0) FROM t"));
  ASSIGN_OR_RETURN(bool row, sum->Step());
  if (!row) return InternalErrorBuilder() << "a sum without a row";
  return sum->Column<int64_t>(0);
}

// What `call` gives in a thread of its own.
template <typename Call>
auto InThread(Call call) {
  return std::async(std::launch::async, call).get();
}

constexpr char kAddOne[] = "INSERT INTO t VALUES (1)";

absl::Status Write(Database &db, std::string_view sql) {
  return db.Write([&](Transaction &t) { return t.Exec(sql); });
}

class DatabaseTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_OK_AND_ASSIGN(tmp_, ScopedTmpfsDirectory::Create("database_"));
  }

  absl::StatusOr<Database> Make(const std::string &name) {
    return Database::Open({.path = tmp_.Child(name)}, [](Connection &c) {
      return c.ExecScript("CREATE TABLE t (v INTEGER); CREATE TABLE b (v)");
    });
  }

  ScopedTmpfsDirectory tmp_;
};

// What a body leaves in the middle of its rows must not reach the next Write(),
// which could not drop the table.
TEST_F(DatabaseTest, AStatementEndsWithTheWriteThatLeftItOpen) {
  absl::Status failure = absl::AbortedError("the body's own");
  struct Case {
    std::string name;
    std::string left_open = "SELECT 1 FROM b";
    absl::Status status = absl::OkStatus();
    bool is_nested = false;
  };
  for (const Case &c : std::vector<Case>{
           {.name = "ok"},
           {.name = "wrote",
            .left_open = "INSERT INTO b VALUES (3), (4) RETURNING v"},
           {.name = "failed", .status = failure},
           {.name = "nested", .status = failure, .is_nested = true},
       }) {
    SCOPED_TRACE(c.name);
    ASSERT_OK_AND_ASSIGN(Database db, Make(c.name));
    ASSERT_THAT(Write(db, "INSERT INTO b VALUES (1), (2)"), IsOk());
    auto passes_over_nested = [&](Transaction &t) -> absl::Status {
      auto leave_open = [&]() -> absl::Status {
        ASSIGN_OR_RETURN(Statement * left, t.Prepared(c.left_open));
        EXPECT_THAT(left->Step(), IsOkAndHolds(true));
        return c.status;
      };
      if (!c.is_nested) return leave_open();
      EXPECT_EQ(t.Nested(leave_open), c.status);
      return absl::OkStatus();
    };
    EXPECT_EQ(db.Write(passes_over_nested),
              c.is_nested ? absl::OkStatus() : c.status);
    EXPECT_THAT(Write(db, "DROP TABLE b"), IsOk());
  }
}

TEST_F(DatabaseTest, AStatementThatFailedServesTheNextWrite) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  ASSERT_THAT(Write(db, "CREATE UNIQUE INDEX once ON t (v)"), IsOk());
  auto add = [](Transaction &t) -> absl::Status {
    ASSIGN_OR_RETURN(Statement * insert, t.Prepared(kAddOne));
    return insert->Step().status();
  };
  ASSERT_THAT(db.Write(add), IsOk());
  ASSERT_THAT(db.Write(add), Not(IsOk()));
  ASSERT_THAT(Write(db, "DELETE FROM t"), IsOk());
  EXPECT_THAT(db.Write(add), IsOk());
}

TEST_F(DatabaseTest, ATransactionIsSeenByItsBodyAndThenByAllOrNone) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  constexpr int64_t kResult = 7;
  for (bool keep : {false, true}) {
    SCOPED_TRACE(keep);
    auto write = [&](Transaction &t) -> absl::StatusOr<int64_t> {
      RETURN_IF_ERROR(t.ExecScript("INSERT INTO t VALUES (1), (2); SELECT 1"));
      EXPECT_EQ(t.Changes(), 2);
      EXPECT_EQ(t.LastInsertRowId(), 2);
      EXPECT_THAT(Sum(t), IsOkAndHolds(3));
      // It may write more, so its state has no number for others.
      uint64_t number = t.Number();
      EXPECT_NE(t.Number(), number);
      EXPECT_THAT(InThread([&] { return db.Read(Sum); }), IsOkAndHolds(0));
      if (!keep) return InternalErrorBuilder() << "no";
      return kResult;
    };
    if (keep) {
      EXPECT_THAT(db.Write(write), IsOkAndHolds(kResult));
    } else {
      EXPECT_THAT(db.Write(write), StatusIs(absl::StatusCode::kInternal, "no"));
    }
    EXPECT_THAT(db.Read(Sum), IsOkAndHolds(keep ? 3 : 0));
  }
}

TEST_F(DatabaseTest, ANestedBodyIsUndoneAlone) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  EXPECT_THAT(db.Write([](Transaction &t) -> absl::Status {
    EXPECT_THAT(t.Nested([&] { return t.Exec(kAddOne); }), IsOk());
    EXPECT_THAT(t.Nested([&]() -> absl::Status {
      RETURN_IF_ERROR(t.Exec(kAddOne));
      return InternalErrorBuilder() << "no";
    }),
                StatusIs(absl::StatusCode::kInternal, "no"));
    return absl::OkStatus();
  }),
              IsOk());
  EXPECT_THAT(db.Read(Sum), IsOkAndHolds(1));
}

// A body that must not run.
absl::Status MayNotRun(const Snapshot &) {
  ADD_FAILURE() << "the body runs";
  return absl::OkStatus();
}

// In a body of its own database or of another, each call is refused at once,
// and no body inside runs. Afterwards each works again, also after a body that
// failed.
TEST_F(DatabaseTest, ABodyUsesNoDatabase) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  ASSERT_OK_AND_ASSIGN(Database other, Make("other"));
  auto uses = [&]() -> absl::Status {
    auto refused = StatusIs(absl::StatusCode::kFailedPrecondition,
                            HasSubstr("the body of a Read() or Write()"));
    for (Database *used : {&db, &other}) {
      SCOPED_TRACE(used == &db ? "its own" : "another");
      EXPECT_THAT(used->Read(MayNotRun), refused);
      EXPECT_THAT(used->Write(MayNotRun), refused);
      EXPECT_THAT(used->MakeDurable(), refused);
      EXPECT_THAT(used->CommittedSinceDurable(), refused);
      EXPECT_THAT(used->Close(), refused);
      EXPECT_THAT(used->StorageFailure(), IsOk());
    }
    return InternalErrorBuilder() << "done";
  };
  auto done = StatusIs(absl::StatusCode::kInternal, "done");
  EXPECT_THAT(db.Read([&](const Snapshot &) { return uses(); }), done);
  EXPECT_THAT(db.Write([&](Transaction &) { return uses(); }), done);
  for (Database *used : {&db, &other}) {
    EXPECT_THAT(used->Read(Sum), IsOkAndHolds(0));
    EXPECT_THAT(Write(*used, kAddOne), IsOk());
    EXPECT_THAT(used->MakeDurable(), IsOk());
    EXPECT_THAT(used->Close(), IsOk());
  }
}

// By the one way into SQL that a Snapshot has, a Transaction too.
TEST_F(DatabaseTest, ABodyDoesNotEndItsTransaction) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  for (std::string_view end : {"COMMIT", "ROLLBACK"}) {
    SCOPED_TRACE(end);
    auto ends = [&](const Snapshot &snapshot, bool may) -> absl::Status {
      EXPECT_THAT(Sum(snapshot), IsOkAndHolds(0));
      ASSIGN_OR_RETURN(Statement * ending, snapshot.Prepared(end));
      EXPECT_EQ(ending->ExecuteOnce().ok(), may);
      // Nor does it begin another.
      EXPECT_THAT(snapshot.Prepared("BEGIN"), Not(IsOk()));
      EXPECT_THAT(snapshot.Prepared(kAddOne), Not(IsOk()));
      return absl::OkStatus();
    };
    EXPECT_THAT(db.Read([&](const Snapshot &s) { return ends(s, true); }),
                Not(IsOk()));
    EXPECT_THAT(db.Write([&](Transaction &t) {
      return ends(t, /*may=*/end == "ROLLBACK");
    }),
                Not(IsOk()));
    EXPECT_THAT(db.Read(Sum), IsOkAndHolds(0));
  }
}

absl::StatusOr<::sqlite3 *> ConnectionOf(const Snapshot &snapshot) {
  ASSIGN_OR_RETURN(Statement * any, snapshot.Prepared("SELECT 1"));
  return sqlite3_db_handle(any->Get());
}

// How often the connection of `snapshot` has begun a transaction.
absl::StatusOr<int> Begun(const Snapshot &snapshot) {
  ASSIGN_OR_RETURN(::sqlite3 * connection, ConnectionOf(snapshot));
  for (sqlite3_stmt *stmt = sqlite3_next_stmt(connection, nullptr);
       stmt != nullptr; stmt = sqlite3_next_stmt(connection, stmt)) {
    if (std::string_view(sqlite3_sql(stmt)) == "BEGIN") {
      return sqlite3_stmt_status(stmt, SQLITE_STMTSTATUS_RUN, /*resetFlg=*/0);
    }
  }
  return 0;
}

// To begin one costs a cached answer more than all else here. A read takes its
// CPU's connection, so the thread stays on one. A body that failed by itself
// ends nothing. The number of the state changes with it.
TEST_F(DatabaseTest, AReadGoesOnWithATransactionUntilACommit) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  InThread([&db] {
    ASSERT_THAT(
        syscalls::sched_setaffinity(0, CpuSetOf(syscalls::sched_getcpu())),
        IsOk());
    absl::flat_hash_set<uint64_t> numbers;
    constexpr size_t kCommits = 3;
    for (size_t commits = 1; commits <= kCommits; ++commits) {
      for (bool fails : {false, true, false}) {
        EXPECT_EQ(db.Read([&](const Snapshot &snapshot) -> absl::Status {
                      EXPECT_THAT(Begun(snapshot), IsOkAndHolds(commits));
                      EXPECT_THAT(Sum(snapshot), IsOkAndHolds(commits - 1));
                      numbers.insert(snapshot.Number());
                      if (fails) return NotFoundErrorBuilder() << "no";
                      return absl::OkStatus();
                    }).ok(),
                  !fails);
      }
      EXPECT_EQ(numbers.size(), commits);
      EXPECT_THAT(Write(db, kAddOne), IsOk());
    }
  });
}

// BEGIN has then opened a transaction, and nothing has taken its state.
TEST_F(DatabaseTest, AReadAfterABeginThatFailedHasAStateFromItsStart) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  InThread([&db] {
    ASSERT_THAT(
        syscalls::sched_setaffinity(0, CpuSetOf(syscalls::sched_getcpu())),
        IsOk());
    // NOLINTNEXTLINE(bedrock-lent-to-body): the test has it fail from outside.
    ASSERT_OK_AND_ASSIGN(::sqlite3 * connection, db.Read(ConnectionOf));
    // SQLite does so by itself after some failures.
    ASSERT_EQ(sqlite3_exec(connection, "ROLLBACK", nullptr, nullptr, nullptr),
              SQLITE_OK);
    ASSERT_EQ(sqlite3_set_authorizer(
                  connection,
                  [](auto /*arg*/, int action, auto pragma, auto, auto, auto) {
                    return action == SQLITE_PRAGMA &&
                                   absl::NullSafeStringView(pragma) ==
                                       "schema_version"
                               ? SQLITE_DENY
                               : SQLITE_OK;
                  },
                  nullptr),
              SQLITE_OK);
    EXPECT_THAT(db.Read(Sum), Not(IsOk()));
    ASSERT_EQ(sqlite3_set_authorizer(connection, nullptr, nullptr), SQLITE_OK);
    EXPECT_THAT(db.Read([&](const Snapshot &snapshot) {
      EXPECT_THAT(InThread([&] { return Write(db, kAddOne); }), IsOk());
      return Sum(snapshot);
    }),
                IsOkAndHolds(0));
  });
}

// Reads that follow each other without a pause: each ends only once the others
// have begun anew. They are more than SQLite has marks for the states that are
// read (WAL_NREADER in wal.c, SQLite 3.53.4: 5).
class Relay {
 public:
  explicit Relay(Database &db) {
    for (int first = 0; first < kThreads; ++first) {
      threads_.emplace_back([this, &db, first] {
        for (int i = first; begun_ < kStop; i += kThreads) {
          AwaitBegun(begun_, i);
          EXPECT_THAT(db.Read([&](const Snapshot &snapshot) {
            return Listing(snapshot, begun_, i);
          }),
                      IsOk());
        }
      });
    }
    begun_.wait(0);
  }
  Relay(const Relay &) = delete;
  Relay &operator=(const Relay &) = delete;
  Relay(Relay &&) = delete;
  Relay &operator=(Relay &&) = delete;
  ~Relay() {
    begun_ = kStop;
    begun_.notify_all();
    for (std::thread &thread : threads_) thread.join();
  }

 private:
  static constexpr int kThreads = 8;
  static constexpr int kStop = 1 << 30;

  static void AwaitBegun(const std::atomic<int> &begun, int bodies) {
    for (int now = begun; now < bodies; now = begun) begun.wait(now);
  }

  // The `i`th body: in the middle of its rows until the others are in theirs.
  static absl::Status Listing(const Snapshot &snapshot, std::atomic<int> &begun,
                              int i) {
    ASSIGN_OR_RETURN(Statement * list, snapshot.Prepared("SELECT v FROM t"));
    RETURN_IF_ERROR(list->Step().status());
    int before = i;
    begun.compare_exchange_strong(before, i + 1);
    begun.notify_all();
    AwaitBegun(begun, i + kThreads);
    return absl::OkStatus();
  }

  std::atomic<int> begun_ = 0;
  std::vector<std::thread> threads_;
};

constexpr int64_t kThreshold = 1000;

// The frames that the file of the log has room for
// (https://sqlite.org/fileformat2.html#walformat).
absl::StatusOr<int64_t> FramesOfLog(const std::string &path) {
  ASSIGN_OR_RETURN(std::string log,
                   ReadFileToString(absl::StrCat(path, "-wal")));
  constexpr int64_t kFrame = 24 + 4096;
  return static_cast<int64_t>(log.size()) / kFrame;
}

// 100 pages and a few of the tree above them.
constexpr char kAddMuch[] = "INSERT INTO b VALUES (zeroblob(100 * 4096))";
constexpr int64_t kMuch = 110;
constexpr int kManyTimes = 50;

// The log's file keeps its greatest length.
TEST_F(DatabaseTest, TheLogIsBoundedUnderReadsWithoutAPause) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  ASSERT_THAT(Write(db, kAddOne), IsOk());
  Relay relay(db);
  for (int i = 0; i < kManyTimes; ++i) {
    ASSERT_THAT(Write(db, kAddMuch), IsOk());
  }
  ASSERT_OK_AND_ASSIGN(int64_t longest, FramesOfLog(tmp_.Child("db")));
  EXPECT_LT(longest, kThreshold + kMuch);
  // It did get that far, or nothing was tested.
  EXPECT_GE(longest, kThreshold);
}

// Nobody reads, but each connection has the transaction of its last read.
TEST_F(DatabaseTest, TheLogIsBoundedWhileNobodyReads) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  ASSERT_THAT(Write(db, kAddOne), IsOk());
  for (int i = 0; i < kManyTimes; ++i) {
    EXPECT_THAT(db.Read(Sum), IsOkAndHolds(1));
    ASSERT_THAT(Write(db, kAddMuch), IsOk());
  }
  ASSERT_OK_AND_ASSIGN(int64_t longest, FramesOfLog(tmp_.Child("db")));
  EXPECT_LT(longest, kThreshold + kMuch);
}

// SQLite copies no log while its connection reads.
TEST_F(DatabaseTest, AHalfReadStatementOfAWriteHoldsNoLogBack) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  ASSERT_THAT(Write(db, kAddOne), IsOk());
  for (int i = 0; i < kManyTimes; ++i) {
    ASSERT_THAT(db.Write([](Transaction &t) -> absl::Status {
      RETURN_IF_ERROR(t.Exec(kAddMuch));
      ASSIGN_OR_RETURN(Statement * list, t.Prepared("SELECT v FROM t"));
      EXPECT_THAT(list->Step(), IsOkAndHolds(true));
      return absl::OkStatus();
    }),
                IsOk());
  }
  ASSERT_OK_AND_ASSIGN(int64_t longest, FramesOfLog(tmp_.Child("db")));
  EXPECT_LT(longest, kThreshold + kMuch);
}

// A connection of this program that no Database knows holds the log back, which
// nothing but this test may do. A full disk does the same.
TEST_F(DatabaseTest, NothingIsWrittenWhileADueLogCannotBeCopied) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  ASSERT_THAT(Write(db, kAddOne), IsOk());
  ASSERT_OK_AND_ASSIGN(
      Connection unknown,
      (ConnectionFactory{
          .path = tmp_.Child("db"), .vfs_name = "unix-excl", .only_reads = true}
           .Open()));
  EXPECT_THAT(unknown.ReadTransaction([&]() -> absl::Status {
    RETURN_IF_ERROR(unknown.Exec("SELECT v FROM t"));
    int wrote = 0;
    while (wrote < kManyTimes && Write(db, kAddMuch).ok()) ++wrote;
    EXPECT_LE(wrote, kThreshold / 100);
    EXPECT_THAT(db.Write(MayNotRun),
                StatusIs(absl::StatusCode::kFailedPrecondition,
                         HasSubstr("another connection reads")));
    EXPECT_THAT(db.Read(Sum), IsOkAndHolds(1));
    EXPECT_THAT(db.StorageFailure(), IsOk());
    return absl::OkStatus();
  }),
              IsOk());
  EXPECT_THAT(Write(db, kAddOne), IsOk());
  EXPECT_THAT(db.Read(Sum), IsOkAndHolds(2));
}

// No file may grow past a size. With more of it than the log ever has, a copy
// of the log fails, and what was committed stays. With less, a commit fails.
TEST_F(DatabaseTest, NothingIsWrittenAfterAStorageFailure) {
  ASSERT_THAT(syscalls::sigaction(SIGXFSZ, SIG_IGN), IsOk());
  ASSERT_OK_AND_ASSIGN(struct rlimit before, syscalls::getrlimit(RLIMIT_FSIZE));
  for (bool commits : {true, false}) {
    SCOPED_TRACE(commits);
    ASSERT_OK_AND_ASSIGN(Database db, Make(commits ? "copy" : "commit"));
    ASSERT_THAT(Write(db, kAddOne), IsOk());
    constexpr rlim_t kForCommits = 5 << 20;
    constexpr rlim_t kForNone = 1 << 17;
    rlim_t room = commits ? kForCommits : kForNone;
    ASSERT_THAT(
        syscalls::setrlimit(RLIMIT_FSIZE,
                            {.rlim_cur = room, .rlim_max = before.rlim_max}),
        IsOk());
    for (int i = 0; i < kManyTimes && db.StorageFailure().ok(); ++i) {
      EXPECT_EQ(Write(db, kAddMuch).ok(), commits);
    }
    ASSERT_THAT(syscalls::setrlimit(RLIMIT_FSIZE, before), IsOk());
    absl::Status failure = db.StorageFailure();
    EXPECT_TRUE(IsStorageFailure(failure)) << failure;
    EXPECT_EQ(db.Write(MayNotRun), failure);
    EXPECT_EQ(db.MakeDurable(), failure);
    EXPECT_THAT(db.Read(Sum), IsOkAndHolds(1));
    EXPECT_THAT(db.Close(), IsOk());
    EXPECT_EQ(db.StorageFailure(), failure);
  }
}

TEST_F(DatabaseTest, ACopyThatFailsAtTheCloseIsTold) {
  ASSERT_THAT(syscalls::sigaction(SIGXFSZ, SIG_IGN), IsOk());
  ASSERT_OK_AND_ASSIGN(struct rlimit before, syscalls::getrlimit(RLIMIT_FSIZE));
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  ASSERT_THAT(Write(db, kAddOne), IsOk());
  ASSERT_THAT(syscalls::setrlimit(RLIMIT_FSIZE,
                                  {.rlim_cur = 1, .rlim_max = before.rlim_max}),
              IsOk());
  absl::Status closed = db.Close();
  ASSERT_THAT(syscalls::setrlimit(RLIMIT_FSIZE, before), IsOk());

  EXPECT_TRUE(IsStorageFailure(closed)) << closed;
  EXPECT_EQ(db.StorageFailure(), closed);
  ASSERT_OK_AND_ASSIGN(Database again,
                       Database::Open({.path = tmp_.Child("db")}));
  EXPECT_THAT(again.Read(Sum), IsOkAndHolds(1));
}

// What SQLite ignores in a transaction; and nothing is open once it fails.
TEST_F(DatabaseTest, ItIsPreparedBeforeItIsUsed) {
  std::string path = tmp_.Child("db");
  EXPECT_THAT(Database::Open({.path = path},
                             [](Connection &) -> absl::Status {
                               return InternalErrorBuilder() << "no";
                             }),
              StatusIs(absl::StatusCode::kInternal, "no"));
  ASSERT_OK_AND_ASSIGN(Database db,
                       Database::Open({.path = path}, [](Connection &c) {
                         return c.ExecScript(
                             "CREATE TABLE p (v INTEGER PRIMARY KEY);"
                             "CREATE TABLE t (v REFERENCES p);"
                             "PRAGMA foreign_keys = OFF");
                       }));
  EXPECT_THAT(Write(db, kAddOne), IsOk());
  EXPECT_THAT(db.Read(Sum), IsOkAndHolds(1));
}

// Notes each step of a statement, of any thread.
class Notes final : public ConnectionObserver {
 public:
  void SqliteStep(std::string_view sql) override
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_) {
    absl::MutexLock lock(mutex_);
    notes_.emplace_back(sql);
  }
  void SqliteTransaction(bool /*sync*/) override {}

  // Those since the last call.
  std::vector<std::string> Take() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_) {
    absl::MutexLock lock(mutex_);
    return std::exchange(notes_, {});
  }

 private:
  absl::Mutex mutex_;
  std::vector<std::string> notes_ ABSL_GUARDED_BY(mutex_);
};

constexpr char kMakeT[] = "CREATE TABLE t (v INTEGER)";

TEST_F(DatabaseTest, WhatOnOpenSetsSeesEachStatementButTheOpenings) {
  Notes notes;
  ASSERT_OK_AND_ASSIGN(Database db,
                       Database::Open(
                           {.path = tmp_.Child("db")},
                           [](Connection &c) { return c.Exec(kMakeT); },
                           [&notes](Connection &c) {
                             c.set_observer(&notes);
                             return absl::OkStatus();
                           }));
  EXPECT_THAT(notes.Take(), ElementsAre(kMakeT));
  ASSERT_THAT(Write(db, kAddOne), IsOk());
  EXPECT_THAT(notes.Take(), ElementsAre("BEGIN IMMEDIATE", kAddOne, "COMMIT"));
  ASSERT_THAT(db.Read(Sum), IsOkAndHolds(1));
  // A step for the PRAGMA's row, and one for its end.
  EXPECT_THAT(notes.Take(),
              ElementsAre("BEGIN", "PRAGMA schema_version",
                          "PRAGMA schema_version", HasSubstr("SELECT")));
  ASSERT_THAT(db.Close(), IsOk());
}

// The first call is for the one that writes, the second for the first that
// reads, which goes on once the third is OK.
TEST_F(DatabaseTest, AConnectionWhoseOnOpenFailsIsNotUsed) {
  ASSERT_OK_AND_ASSIGN(Database other, Make("other"));
  for (int fails : {1, 2}) {
    SCOPED_TRACE(fails);
    std::atomic<int> calls = 0;
    Database *used = nullptr;
    auto open = [&] {
      return Database::Open(
          {.path = tmp_.Child("db")},
          [](Connection &c) {
            return c.ExecScript("CREATE TABLE IF NOT EXISTS t (v INTEGER)");
          },
          [&calls, &used, fails](Connection &) -> absl::Status {
            if (used != nullptr) {
              EXPECT_THAT(used->Read(MayNotRun),
                          StatusIs(absl::StatusCode::kFailedPrecondition));
            }
            if (++calls == fails) return InternalErrorBuilder() << "no";
            return absl::OkStatus();
          });
    };
    auto refused = StatusIs(absl::StatusCode::kInternal, "no");
    if (fails == 1) EXPECT_THAT(open(), refused);
    ASSERT_OK_AND_ASSIGN(Database db, open());
    used = &other;
    if (fails == 2) EXPECT_THAT(db.Read(MayNotRun), refused);
    EXPECT_THAT(db.Read(Sum), IsOkAndHolds(0));
    EXPECT_EQ(calls, 3);
  }
}

// More threads than CPUs, in a body at once, so each has a connection of its
// own. One whose on_open did not run has no observer, and one on which it ran
// twice is found twice.
TEST_F(DatabaseTest, OnOpenRunsOnceForEachOfManyThatReadAtOnce) {
  Notes notes;
  absl::Mutex mutex;
  std::vector<uintptr_t> opened;
  ASSERT_OK_AND_ASSIGN(
      Database db, Database::Open(
                       {.path = tmp_.Child("db")},
                       [](Connection &c) { return c.Exec(kMakeT); },
                       [&](Connection &c) {
                         c.set_observer(&notes);
                         absl::MutexLock lock(mutex);
                         opened.push_back(reinterpret_cast<uintptr_t>(c.Get()));
                         return absl::OkStatus();
                       }));
  unsigned int readers = std::thread::hardware_concurrency() + 2;
  std::atomic<unsigned int> in_body = 0;
  std::vector<std::thread> threads;
  threads.reserve(readers);
  for (unsigned int i = 0; i < readers; ++i) {
    threads.emplace_back([&] {
      EXPECT_THAT(db.Read([&](const Snapshot &snapshot) {
        in_body.fetch_add(1);
        in_body.notify_all();
        for (unsigned int now = in_body; now < readers; now = in_body) {
          in_body.wait(now);
        }
        return Sum(snapshot);
      }),
                  IsOkAndHolds(0));
    });
  }
  for (std::thread &thread : threads) thread.join();
  std::vector<std::string> noted = notes.Take();
  EXPECT_EQ(absl::c_count_if(
                noted,
                [](std::string_view sql) { return sql.starts_with("SELECT"); }),
            readers);
  absl::MutexLock lock(mutex);
  EXPECT_EQ(opened.size(), readers + 1);
  absl::c_sort(opened);
  EXPECT_EQ(absl::c_adjacent_find(opened), opened.end());
}

TEST_F(DatabaseTest, ItTellsWhatIsNotDurableYet) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  EXPECT_THAT(db.CommittedSinceDurable(), IsOkAndHolds(true));
  ASSERT_THAT(db.MakeDurable(), IsOk());
  EXPECT_THAT(db.CommittedSinceDurable(), IsOkAndHolds(false));
  ASSERT_THAT(db.Read(Sum), IsOkAndHolds(0));
  EXPECT_THAT(db.CommittedSinceDurable(), IsOkAndHolds(false));
  ASSERT_THAT(Write(db, kAddOne), IsOk());
  EXPECT_THAT(db.CommittedSinceDurable(), IsOkAndHolds(true));
}

TEST_F(DatabaseTest, ATransactionThatSqliteUndidIsNotOpen) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  ASSERT_THAT(Write(db, "CREATE UNIQUE INDEX i ON t (v)"), IsOk());
  EXPECT_THAT(db.Write([](Transaction &t) -> absl::Status {
    RETURN_IF_ERROR(t.Exec(kAddOne));
    EXPECT_THAT(t.Exec(kAddOne), Not(IsOk()));
    EXPECT_EQ(t.IsOpen(), true);
    EXPECT_THAT(t.Exec("INSERT OR ROLLBACK INTO t VALUES (1)"), Not(IsOk()));
    EXPECT_EQ(t.IsOpen(), false);
    return absl::OkStatus();
  }),
              Not(IsOk()));
  EXPECT_THAT(db.Read(Sum), IsOkAndHolds(0));
}

// The lock is a process's own, so the other program is a real one. It is forked
// before this one opens the database: SQLite's table of the open files would go
// with the fork.
TEST_F(DatabaseTest, AnotherProgramCannotReadIt) {
  std::string path = tmp_.Child("db");
  ASSERT_OK_AND_ASSIGN(auto ends,
                       syscalls::socketpair(AF_UNIX, SOCK_STREAM, 0));
  auto &[from, to] = ends;
  ASSERT_OK_AND_ASSIGN(pid_t other, syscalls::fork());
  if (other == 0) {
    to = FileDescriptor();
    char byte = 0;
    bool told = BackingRead(from, &byte, 1).ok();
    absl::Status opened = ConnectionFactory{.path = path}.Open().status();
    syscalls::_exit(told && SaysLocked(opened) ? 0 : 1);
  }
  absl::StatusOr<Database> db = Make("db");
  to = FileDescriptor();
  int status = 0;
  ASSERT_THAT(syscalls::waitpid(other, &status, 0), IsOkAndHolds(other));
  ASSERT_THAT(db, IsOk());
  EXPECT_EQ(status, 0);
}

TEST_F(DatabaseTest, AClosedDatabaseIsNotUsed) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  ASSERT_THAT(db.Read(Sum), IsOkAndHolds(0));
  Database moved = std::move(db);
  auto closed = StatusIs(absl::StatusCode::kFailedPrecondition,
                         HasSubstr("the database is closed"));
  auto expect_closed = [&](Database &used) {
    EXPECT_THAT(used.Read(Sum), closed);
    EXPECT_THAT(Write(used, kAddOne), closed);
    EXPECT_THAT(used.MakeDurable(), closed);
    EXPECT_THAT(used.CommittedSinceDurable(), closed);
    EXPECT_THAT(used.StorageFailure(), IsOk());
    EXPECT_THAT(used.Close(), IsOk());
  };
  // NOLINTNEXTLINE(bugprone-use-after-move): it has a state for that.
  expect_closed(db);
  EXPECT_THAT(moved.Read(Sum), IsOkAndHolds(0));
  ASSERT_THAT(moved.Close(), IsOk());
  expect_closed(moved);
  // The file is free for the next, and an assignment closes what was there.
  ASSERT_OK_AND_ASSIGN(moved, Database::Open({.path = tmp_.Child("db")}));
  EXPECT_THAT(moved.Read(Sum), IsOkAndHolds(0));
  moved = std::move(db);
  EXPECT_THAT(Database::Open({.path = tmp_.Child("db")}), IsOk());
}

// The first read opens a connection.
TEST_F(DatabaseTest, AReadMakesNoDatabaseWhereTheFileIsGone) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  ASSERT_THAT(syscalls::rename(tmp_.Child("db"), tmp_.Child("gone")), IsOk());
  EXPECT_THAT(db.Read(MayNotRun), Not(IsOk()));
  EXPECT_THAT(syscalls::rename(tmp_.Child("gone"), tmp_.Child("db")), IsOk());
  EXPECT_THAT(db.Read(Sum), IsOkAndHolds(0));
}

TEST_F(DatabaseTest, WhatItDoesNotOpen) {
  std::string path = tmp_.Child("db");
  for (const ConnectionFactory &special :
       {ConnectionFactory{.path = path, .only_user = true},
        ConnectionFactory{.path = path, .only_look = true},
        ConnectionFactory{.path = path, .only_reads = true},
        ConnectionFactory{.path = path, .only_writer = true},
        ConnectionFactory{.path = path, .vfs_name = "unix"}}) {
    EXPECT_THAT(Database::Open(special),
                StatusIs(absl::StatusCode::kInvalidArgument));
  }
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  EXPECT_THAT(Database::Open({.path = tmp_.Child("db")}),
              StatusIs(absl::StatusCode::kUnavailable));
  ASSERT_THAT(db.Close(), IsOk());
  EXPECT_THAT(
      Database::Open({.path = tmp_.Child("db"), .flags = SQLITE_OPEN_READONLY}),
      StatusIs(absl::StatusCode::kFailedPrecondition,
               HasSubstr("may not write")));
  EXPECT_THAT(Database::Open({.path = ":memory:"}),
              StatusIs(absl::StatusCode::kFailedPrecondition,
                       HasSubstr("without a file")));
}

// With --config=tsan: threads share no connection at once. More of them than
// CPUs, and two that write.
TEST_F(DatabaseTest, ThreadsReadWhileOthersWrite) {
  ASSERT_OK_AND_ASSIGN(Database db, Make("db"));
  unsigned int readers = std::thread::hardware_concurrency() + 2;
  constexpr int kWriters = 2;
  constexpr int kRounds = 100;
  std::atomic<int64_t> written = 0;
  absl::Mutex mutex;
  absl::flat_hash_map<uint64_t, int64_t> sums;  // of each state, by its number
  std::vector<std::thread> threads;
  threads.reserve(readers + kWriters);
  for (unsigned int i = 0; i < readers; ++i) {
    threads.emplace_back([&] {
      for (int round = 0; round < kRounds; ++round) {
        // What was written before a read began is in it.
        int64_t least = written;
        EXPECT_THAT(db.Read(Sum), IsOkAndHolds(::testing::Ge(least)));
        EXPECT_THAT(db.StorageFailure(), IsOk());
        EXPECT_THAT(db.Read([&](const Snapshot &snapshot) -> absl::Status {
          ASSIGN_OR_RETURN(int64_t sum, Sum(snapshot));
          absl::MutexLock lock(mutex);
          EXPECT_EQ(sums.insert({snapshot.Number(), sum}).first->second, sum);
          return absl::OkStatus();
        }),
                    IsOk());
      }
    });
  }
  for (int i = 0; i < kWriters; ++i) {
    threads.emplace_back([&] {
      for (int round = 0; round < kRounds; ++round) {
        EXPECT_THAT(Write(db, kAddOne), IsOk());
        ++written;
      }
    });
  }
  for (std::thread &thread : threads) thread.join();
  EXPECT_THAT(db.Read(Sum), IsOkAndHolds(kWriters * kRounds));
}

}  // namespace
}  // namespace bedrock::sqlite3
