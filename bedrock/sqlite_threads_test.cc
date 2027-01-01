// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Connections of several threads to one database. With --config=tsan this says
// that SQLite reads and writes the log's index without a data race
// (third_party/sqlite/README.md).

// No proof: tried crux-llvm, which runs one thread. It proves the header's part
// (sqlite_proof/wal_header_proof_test.cc), and not that SQLite has no other
// place that races.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#include "absl/functional/any_invocable.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/sqlite.h"
#include "bedrock/sqlite_one_program.h"
#include "bedrock/status.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock::sqlite3 {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::StatusIs;

constexpr int kRounds = 200;
// In one transaction, where no lock of SQLite orders the threads.
constexpr int kRepeats = 20;

// What a lock in the way gives. A thread then goes on to its next round.
auto IsOkOrBusy() {
  return ::testing::AnyOf(IsOk(), StatusIs(absl::StatusCode::kUnavailable));
}

// Keeps the sum of v at 0. What is undone has changed every page that is read,
// and they do not fit the cache, so the log had them already. The database
// grows and shrinks.
absl::Status Write(Connection &db, int round) {
  return db.Transaction([&]() -> absl::Status {
    RETURN_IF_ERROR(db.Exec("UPDATE t SET v = v + 1 WHERE k = 1"));
    RETURN_IF_ERROR(db.Exec("UPDATE t SET v = v - 1 WHERE k = 2"));
    for (int i = 0; i < kRepeats; ++i) {
      absl::Status undone = db.Transaction([&]() -> absl::Status {
        RETURN_IF_ERROR(db.Exec("UPDATE t SET v = v + 1"));
        return AbortedErrorBuilder() << "undo it";
      });
      if (!absl::IsAborted(undone)) return undone;
    }
    return db.Exec(round % 2 == 0 ? "DELETE FROM t WHERE k > 60"
                                  : "INSERT OR REPLACE INTO t "
                                    "SELECT k + 60, 0, b FROM t WHERE k <= 40");
  });
}

// By SQLite's own VFS, or with the index in the memory of one program.
class SqliteThreadsTest : public ::testing::TestWithParam<NamedInput<bool>> {};

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(Vfs, SqliteThreadsTest,
                         ::testing::Values(NamedInput<bool>{"Unix", false},
                                           NamedInput<bool>{"OneProgram",
                                                            true}),
                         CaseName());

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(SqliteThreadsTest, EachReadIsOfOneCommit) {
  ConnectionFactory factory = {.path = absl::StrCat(::testing::TempDir(),
                                                    "/threads-",
                                                    GetParam().name, ".db")};
  ASSERT_OK_AND_ASSIGN(std::unique_ptr<OneProgramDatabase> database,
                       OneProgramDatabase::Make(factory));
  auto open = [&] {
    return GetParam().input ? database->Connect() : factory.Open();
  };
  ASSERT_OK_AND_ASSIGN(Connection first, open());
  ASSERT_THAT(
      first.ExecScript("CREATE TABLE t (k INTEGER PRIMARY KEY, v, b);"
                       "WITH RECURSIVE n (k) AS (SELECT 1 UNION ALL "
                       "SELECT k + 1 FROM n LIMIT 100) "
                       "INSERT INTO t SELECT k, 0, zeroblob(1000) FROM n"),
      IsOk());
  std::atomic<int> reads = 0;
  std::vector<Connection> connections;
  std::vector<absl::AnyInvocable<absl::Status(Connection &, int)>> rounds;
  auto add = [&](auto round_of) {
    ASSERT_OK_AND_ASSIGN(Connection connection, open());
    ASSERT_THAT(connection.Exec("PRAGMA cache_size = 3"), IsOk());
    connections.push_back(std::move(connection));
    rounds.emplace_back(std::move(round_of));
  };
  add([](Connection &db, int round) { return Write(db, round); });
  for (int reader = 0; reader < 2; ++reader) {
    add([&](Connection &db, int) {
      return db.ReadTransaction([&]() -> absl::Status {
        for (int i = 0; i < kRepeats; ++i) {
          ASSIGN_OR_RETURN(Statement * sum,
                           db.Prepared("SELECT sum(v) FROM t"));
          RETURN_IF_ERROR(sum->ForEachRow([&](Statement &row) {
            EXPECT_EQ(row.Column<int64_t>(0), 0);
            ++reads;
            return absl::OkStatus();
          }));
        }
        return absl::OkStatus();
      });
    });
  }
  add([](Connection &db, int round) {
    return db.Exec(round % 2 == 0 ? "PRAGMA wal_checkpoint(PASSIVE)"
                                  : "PRAGMA wal_checkpoint(TRUNCATE)");
  });
  // All are open before the first thread starts.
  std::vector<std::thread> threads;
  threads.reserve(rounds.size());
  for (size_t i = 0; i < rounds.size(); ++i) {
    threads.emplace_back([&db = connections[i], &round_of = rounds[i]] {
      for (int round = 0; round < kRounds; ++round) {
        ASSERT_THAT(round_of(db, round), IsOkOrBusy());
      }
    });
  }
  for (std::thread &thread : threads) thread.join();
  EXPECT_GT(reads, 0);
}

}  // namespace
}  // namespace bedrock::sqlite3
