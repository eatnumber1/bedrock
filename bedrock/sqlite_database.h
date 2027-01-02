// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_SQLITE_DATABASE_H_
#define BEDROCK_SQLITE_DATABASE_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/functional/any_invocable.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/sqlite.h"

namespace bedrock::sqlite3 {

class StateNumber;

// One state of a database, to read: what Database::Read() gives its body. Who
// only reads takes a `const Snapshot &`, and so can also read for who writes.
class [[clang::annotate("bedrock::lent")]] Snapshot {
 public:
  Snapshot(const Snapshot &) = delete;
  Snapshot &operator=(const Snapshot &) = delete;
  Snapshot(Snapshot &&) = delete;
  Snapshot &operator=(Snapshot &&) = delete;
  ~Snapshot() = default;

  // As Connection::Prepared(). Neither the statement nor a text of its rows may
  // be used after the body: another thread may have them by then. It may be
  // left in the middle of its rows.
  absl::StatusOr<Statement *absl_nonnull> Prepared(std::string_view sql) const;

  // Two snapshots of one Database with the same number show the same state: who
  // kept what it found in one need not read it again in the other. Where the
  // numbers differ the state may still be the same. A Transaction has another
  // one at each call.
  uint64_t Number() const;

 protected:
  // Without a `number` each Number() is another one of `numbers`.
  Snapshot(Connection &connection ABSL_ATTRIBUTE_LIFETIME_BOUND,
           StateNumber &numbers ABSL_ATTRIBUTE_LIFETIME_BOUND,
           std::optional<uint64_t> number)
      : connection_(connection), numbers_(numbers), number_(number) {}

  Connection &connection_;

 private:
  friend class Database;

  StateNumber &numbers_;
  const std::optional<uint64_t> number_;
};

// The transaction of a Database::Write(), for its body. As a Snapshot it shows
// what the body itself has written.
class Transaction final : public Snapshot {
 public:
  // As Connection's. A PRAGMA that SQLite ignores in a transaction belongs in
  // the `prepare` of Database::Open().
  absl::Status Exec(std::string_view sql);
  absl::Status ExecScript(std::string_view sql);
  int64_t LastInsertRowId() const;
  int64_t Changes() const;

  // False once SQLite has undone the whole of it, as it does after some
  // failures. Each later statement fails, and so does the Write().
  bool IsOpen() const;

  // Runs `body`, and undoes what it wrote, and no more, if it is not OK: for a
  // function that is atomic by itself and has its caller's transaction. Returns
  // the status of `body`.
  absl::Status Nested(absl::FunctionRef<absl::Status()> body);

 private:
  friend class Database;
  using Snapshot::Snapshot;
};

// A database that the threads of this program read while one of them writes.
// Any thread may call Read() and Write(). No other program can open it
// meanwhile, and nothing else in this one may, nor close a descriptor of its
// file (ConnectionFactory::only_user). A child of fork(2) may not use one
// of its parent, nor destroy it.

// It has one connection that writes. The most that read are as many as the
// machine has CPUs or, if that is more, as reads were ever in progress at once.
// They stay open until Close().

// Its log is never longer than SQLite's threshold (PRAGMA wal_autocheckpoint,
// 1000 frames) and what one transaction writes: the Write() that reaches the
// threshold waits, once it has committed, until the reads that had begun have
// ended, and copies the log into the database.
class [[clang::annotate("bedrock::keeps_nothing_lent")]] Database {
 public:
  // Opens the database of `factory`, which names no connection of a special
  // kind (only_user and the like) and no VFS, or InvalidArgument. It is a file
  // to which this program may write, or FailedPrecondition. Unavailable if
  // another program or Database has it open.
  static absl::StatusOr<Database> Open(ConnectionFactory factory);

  // The same, and runs `prepare` before anything else can read or write: for
  // what SQLite does in no transaction, as a migration without foreign keys.
  // The connection is the one that writes later, so a setting stays. If
  // `prepare` is not OK, closes the database and returns its status. Those that
  // read do not have its settings.
  static absl::StatusOr<Database> Open(
      ConnectionFactory factory,
      absl::FunctionRef<absl::Status(Connection &)> prepare);

  // The same, and runs `on_open` once with each connection that the database
  // ever opens: for what SQLite has for one connection alone, such as
  // set_observer(), sqlite3_trace_v2() and sqlite3_progress_handler(). First
  // with the one that writes, before `prepare`; then with each that reads, in
  // the first Read() that needs it. If it is not OK, closes the connection, and
  // that Open() or Read() returns its status. A later Read() tries again.

  // What it sets sees every statement after it: `prepare`, each BEGIN, COMMIT
  // and ROLLBACK, and the `PRAGMA schema_version` by which a read takes its
  // state (an observer hears its two steps). It sees none of the PRAGMAs that
  // open the connection. This is so for the one that writes and for each that
  // reads.

  // The Database keeps `on_open` until it is destroyed, to open more that read.
  // So what it captures by reference, and what it gives a connection, must
  // outlive the Database: no local of the function that calls Open() and
  // returns the Database. Several threads may run it, and what it sets, at
  // once. It may not keep the connection, nor use a Database.
  static absl::StatusOr<Database> Open(
      ConnectionFactory factory,
      absl::FunctionRef<absl::Status(Connection &)> prepare,
      absl::AnyInvocable<absl::Status(Connection &) const> on_open
      [[clang::annotate("bedrock::lends_to_body")]]);

  Database(Database &&) noexcept;
  Database &operator=(Database &&) noexcept;
  Database(const Database &) = delete;
  Database &operator=(const Database &) = delete;
  // As Close(), with any error logged.
  ~Database();

  // Runs `body`, which takes a `const Snapshot &`, with the database as the
  // last commit left it, and returns what it does, an absl::Status or StatusOr:
  //
  //   ASSIGN_OR_RETURN(int64_t rows, db.Read(CountRows));
  //
  // No read waits, for another or for a write, unless others are moving all
  // four of the log's read marks as it begins. SQLite then tries up to 100
  // times, after the 5th with a sleep before each, and at last it is Internal
  // (SQLITE_PROTOCOL: walTryBeginRead in wal.c, SQLite 3.53.4).

  // Not OK either if `body` passed over a failure after which it read another
  // state. FailedPrecondition in the body of a Read() or Write() of any
  // Database, which reads by what it was given.

  // `body` may not wait for another thread, which may itself wait for a
  // Write(): that one waits for `body`. Nor may it suspend, as a coroutine
  // does. Each such body is given to a parameter with this annotation.
  template <typename Body>
  auto Read(const Body &body [[clang::annotate("bedrock::waits_for_no_thread"),
                               clang::annotate("bedrock::lends_to_body")]]) {
    return Give<const Snapshot &>(
        body, [this](absl::FunctionRef<absl::Status(const Snapshot &)> run) {
          return RunRead(run);
        });
  }

  // Runs `body`, which takes a `Transaction &`, in a transaction, after the
  // Write() in progress if there is one, and returns what it does, as Read().
  // Commits if `body` is OK, and is then OK itself; else undoes it all.
  // `durability` is as for Connection::Transaction(). `body` may wait for a
  // disk, which only other writes then wait for, but for no thread that may
  // itself wait for a Write(). It may not suspend.

  // Fails before `body` runs: in the body of a Read() or Write() of any
  // Database (FailedPrecondition), after a StorageFailure() (that failure), and
  // while the log is at the threshold and cannot be copied (for want of space,
  // say).
  template <typename Body>
  auto Write(const Body &body [[clang::annotate("bedrock::waits_for_no_write"),
                                clang::annotate("bedrock::lends_to_body")]],
             Durability durability = Durability::kNormal) {
    return Give<Transaction &>(
        body, [&](absl::FunctionRef<absl::Status(Transaction &)> run) {
          return RunWrite(run, durability);
        });
  }

  // As Connection's, after the Write() in progress. Refused as Write() is.
  absl::Status MakeDurable();

  // Whether anything was committed since the last MakeDurable() that was OK, or
  // else since the opening, by `prepare` too. If not, MakeDurable() is not
  // needed. After the Write() in progress. FailedPrecondition in the body of a
  // Read() or Write().
  absl::StatusOr<bool> CommittedSinceDurable() const;

  // As Connection's. Waits for nothing, and may be asked anywhere.
  absl::Status StorageFailure() const;

  // Copies the log and closes the database. Nothing reads or writes meanwhile.
  // Not OK if the copy fails: what was committed is then in the log, for the
  // next Open(). A failure of the storage is StorageFailure()'s from then on.
  // After one that was there before, it copies nothing and is OK.
  // After it, and after a move from this, no call but StorageFailure() and
  // Close() is OK. FailedPrecondition in the body of a Read() or Write().
  absl::Status Close();

 private:
  struct State;

  explicit Database(absl_nonnull std::unique_ptr<State> state);

  // What `body` returned when `run` ran it, or the failure of `run`.
  template <typename Given, typename Body, typename Run>
  static std::invoke_result_t<const Body &, Given> Give(const Body &body,
                                                        Run run) {
    using Result = std::invoke_result_t<const Body &, Given>;
    if constexpr (std::is_same_v<Result, absl::Status>) {
      return run(body);
    } else {
      static_assert(!std::is_same_v<Result, absl::StatusOr<std::string_view>> &&
                        !std::is_same_v<Result, absl::StatusOr<Statement *>>,
                    "a statement and the texts of its rows end with the body");
      std::optional<Result> result;
      absl::Status ran = run([&](Given given) -> absl::Status {
        result.emplace(body(given));
        return result->status();
      });
      if (!ran.ok()) return ran;
      return std::move(result).value_or(std::move(ran));
    }
  }

  absl::Status RunRead(absl::FunctionRef<absl::Status(const Snapshot &)> body);
  absl::Status RunWrite(absl::FunctionRef<absl::Status(Transaction &)> body,
                        Durability durability);

  // Why this thread may not use the database now, or OK.
  absl::Status EnsureMayCall() const;

  absl_nullable std::unique_ptr<State> state_;
};

}  // namespace bedrock::sqlite3

#endif  // BEDROCK_SQLITE_DATABASE_H_
