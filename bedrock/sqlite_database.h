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
// file (ConnectionFactory::only_user).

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
  // No read waits, for another or for a write. Not OK either if `body` passed
  // over a failure after which it read another state.
  // FailedPrecondition in the body of a Read() or Write() of any Database,
  // which reads by what it was given.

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

  // As Connection's. Waits for nothing, and may be asked anywhere.
  absl::Status StorageFailure() const;

  // Copies the log and closes the database. Nothing reads or writes meanwhile.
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
