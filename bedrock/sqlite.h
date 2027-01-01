// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_SQLITE_H_
#define BEDROCK_SQLITE_H_

// SQLite (https://sqlite.org) with statuses for errors: connections, cached
// statements, transactions, and what tells whether a commit is on the disk.

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/container/flat_hash_map.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "bedrock/guarantee.h"
#include "bedrock/span_of.h"
#include "sqlite3.h"

// The C sqlite3 API declares a type named `sqlite3` (see <sqlite3.h>) at
// global scope, so this namespace cannot also be named `sqlite3` at global
// scope. Nest it under `bedrock` instead.
namespace bedrock::sqlite3 {

class Connection;
class Database;
class StateNumber;
class Statement;
struct ConnectionFactory;
struct ConnectionState;
struct WalState;

// Hears what a connection does, to count what a request costs. The methods must
// not use the connection.
class ConnectionObserver {
 public:
  ConnectionObserver() = default;
  ConnectionObserver(const ConnectionObserver &) = delete;
  ConnectionObserver &operator=(const ConnectionObserver &) = delete;
  ConnectionObserver(ConnectionObserver &&) = delete;
  ConnectionObserver &operator=(ConnectionObserver &&) = delete;
  virtual ~ConnectionObserver();

  // A statement is about to be stepped.
  virtual void SqliteStep(std::string_view sql) = 0;
  // An outermost Transaction() is about to begin. `sync`: its COMMIT fsyncs.
  virtual void SqliteTransaction(bool sync) = 0;
};

// How durable a Connection::Transaction()'s COMMIT must be.
enum class Durability {
  // The connection's default, synchronous=NORMAL (see ConnectionFactory):
  // in WAL mode a commit reaches the WAL with write(2) but is not fsynced,
  // so a power loss (not a process crash) can roll back a suffix of
  // recently committed transactions. Every surviving state is still a
  // consistent prefix of the committed ones (the WAL's chained frame
  // checksums guarantee that).
  kNormal,
  // synchronous=FULL for this one transaction: in WAL mode the WAL is
  // fsynced as part of the COMMIT (sqlite3.c sqlite3WalFrames: `isCommit &&
  // WAL_SYNC_FLAGS(sync_flags)` -> sqlite3OsSync, with the commit sync flags
  // set only when the pager's fullSync is, i.e. synchronous >= FULL), so
  // once Transaction() returns OK the transaction -- and, WAL frames being
  // appended in order, every transaction committed before it -- survives a
  // power loss. Costs one fdatasync of the WAL (plus a device cache flush).
  // SQLite syncs nothing for a transaction that changed no byte of the main
  // database, so Transaction() then does it with MakeDurable(). Of the earlier
  // commits to an attached database it promises nothing.

  // A database in memory has nothing to sync: this is kNormal there.
  kSync,
};

// Trait used to give Bind()/Column() a single overload that handles
// std::optional<T> generically (bind NULL / report nullopt for an empty
// optional, delegate to the T overload otherwise), instead of writing out
// every T x optional<T> combination by hand.
template <typename T>
struct IsOptional : std::false_type {};
template <typename T>
struct IsOptional<std::optional<T>> : std::true_type {
  using Value = T;
};

// A single prepared SQL statement. Owns a `sqlite3_stmt*`.
//
// Statements are move-only and are meant to live exactly one place: inside
// the statement cache of a Connection (see Connection::Prepared()). No
// other class should hold a Statement member -- ask the owning Connection
// for one instead.
//
// See https://www.sqlite.org/c3ref/stmt.html
class [[clang::annotate("bedrock::lent")]] Statement {
 public:
  Statement();
  ~Statement();

  // Prepares `sql` against `db`. Only a single SQL statement may appear in
  // `sql`; trailing text after it is an error. Most callers should go
  // through Connection::Prepared() instead, which caches and resets
  // statements for reuse rather than preparing a fresh one every time.
  static absl::StatusOr<Statement> Prepare(Connection &db, std::string_view sql,
                                           unsigned int flags = 0);

  // The return status from Reset indicates whether or not the previous
  // evaluation of this prepared statement completed successfully.
  //
  // Any SQL statement variables that had values bound to them retain their
  // values -- see ClearBindings to also remove those.
  absl::Status Reset();

  // Resets all host parameters to NULL. Does not affect Step()'s position;
  // call Reset() (or Step() to completion) for that.
  absl::Status ClearBindings();

  // Bind() overloads. The leftmost SQL parameter has an index of 1, not 0.
  absl::Status Bind(int index, int64_t value);
  absl::Status Bind(int index, int value);
  // Stored as the int64 bit pattern of `value` (i.e. via std::bit_cast);
  // SQLite has no native unsigned integer type. Column<uint64_t> reverses
  // this, so values round-trip exactly, but the value stored in the
  // database is a signed 64-bit integer whose bit pattern happens to equal
  // `value` -- other tools reading the column directly will see it as
  // (possibly negative) int64.
  absl::Status Bind(int index, uint64_t value);
  absl::Status Bind(int index, double value);
  // Bound as the integer 0 or 1.
  absl::Status Bind(int index, bool value);
  // Text must be UTF-8. The bytes are copied (SQLITE_TRANSIENT), so `value`
  // need not outlive this call.
  absl::Status Bind(int index, std::string_view value);
  // Binds a BLOB. The bytes are copied (SQLITE_TRANSIENT). An empty span
  // binds a zero-length BLOB, not SQL NULL -- use Null()/nullopt for NULL.
  absl::Status Bind(int index, std::span<const uint8_t> value);
  // The same of one that no log may have: Step() then logs the statement
  // without its values, from now on.
  absl::Status BindSecret(int index, std::span<const uint8_t> value);
  // Binds SQL NULL. Same effect as Null(index).
  absl::Status Bind(int index, std::nullopt_t);
  absl::Status Null(int index);
  // Binds NULL for an empty optional, or delegates to the Bind() overload
  // for T otherwise.
  template <typename T>
    requires IsOptional<T>::value
  absl::Status Bind(int index, T value);

  // Binds args... to parameters 1..sizeof...(args), in order. Stops (without
  // binding the rest) at the first failing Bind() and returns its status.
  template <typename... Args>
  absl::Status BindAll(Args &&...args);

  // Column() overloads for reading the current row. The leftmost column of
  // the result set has index 0. Undefined if there is no current row (i.e.
  // Step() has not been called, or last returned false) or if `index` is out
  // of range.
  template <std::same_as<int64_t> T>
  T Column(int index);
  template <std::same_as<int> T>
  T Column(int index);
  // Reverses Bind(index, uint64_t) -- see its comment.
  template <std::same_as<uint64_t> T>
  T Column(int index);
  template <std::same_as<double> T>
  T Column(int index);
  template <std::same_as<std::string> T>
  T Column(int index);
  // Valid until the next call to Step(), Reset(), or a type conversion of
  // this same column (e.g. calling Column<std::string>() on it).
  template <std::same_as<std::string_view> T>
  T Column(int index);
  template <std::same_as<std::vector<uint8_t>> T>
  T Column(int index);
  // nullopt iff the column is SQL NULL (checked via ColumnIsNull(), not by
  // inferring NULL from an empty/zero value -- this is what correctly tells
  // apart NULL from e.g. a zero-length blob). Otherwise delegates to
  // Column<T>().
  template <typename T>
    requires IsOptional<T>::value
  T Column(int index);

  // The integer in the column as a type narrower than SQLite's 64 bits, or
  // the error a malformed column gives (InvalidArgument, naming the column
  // and its value) if it does not fit: a value cut to T would pass for
  // another one. A bool is 0 or 1 and nothing else: a damaged flag is no
  // "yes". There is no Column<bool>, which could only guess. NULL reads as 0
  // (false), as Column<int64_t> reads it.
  template <std::integral T>
    requires(sizeof(T) < sizeof(int64_t))
  absl::StatusOr<T> ColumnInRange(int index);

  bool ColumnIsNull(int index);

  // Advances to the next row. Returns true if a row is now available (and
  // its columns may be read via Column()), false if the statement has
  // finished (SQLITE_DONE).
  absl::StatusOr<bool> Step();

  // Steps until done, calling fn(*this) once per row in order. Stops and
  // returns the first error encountered, from either Step() or fn(). Resets
  // the statement (but does not clear bindings) before returning, whether or
  // not that happened successfully.
  absl::Status ForEachRow(absl::FunctionRef<absl::Status(Statement &)> fn);

  // For statements that produce no rows (e.g. INSERT/UPDATE/DELETE without a
  // RETURNING clause): steps once, expecting SQLITE_DONE, then resets.
  absl::Status ExecuteOnce();

  // https://www.sqlite.org/c3ref/expanded_sql.html
  std::string_view Sql() const;
  // For logging only (VLOG(3)) -- expands bound parameter values into the
  // SQL text, which is not cheap.
  std::string ExpandedSql() const;

  sqlite3_stmt *absl_nullable Get() const;

  Statement(Statement &&) noexcept;
  Statement(const Statement &) = delete;
  Statement &operator=(Statement &&) noexcept;
  Statement &operator=(const Statement &) = delete;

 private:
  friend class Connection;

  // `state`: Connection::state_'s.
  Statement(sqlite3_stmt &stmt ABSL_ATTRIBUTE_LIFETIME_BOUND,
            ConnectionState &state ABSL_ATTRIBUTE_LIFETIME_BOUND);

  // Prepare() and Step() without Connection::EnsureReady(), for
  // Connection::Cached() and Connection::Run() so Undo()/RollBack() never
  // recurse.
  static absl::StatusOr<Statement> PrepareUnchecked(Connection &db,
                                                    std::string_view sql,
                                                    unsigned int flags = 0);
  int StepRaw();
  absl::Status RunUnchecked();

  // Builds the absl::Status for a failing sqlite3_* return code `rc`
  // produced against this statement, pulling the detailed message from the
  // owning connection (via sqlite3_db_handle). Returns OkStatus() for
  // SQLITE_OK.
  absl::Status StatusFromRc(int rc) const;

  // The size of the column's text or blob, which SQLite counts in an int that
  // is never negative (https://www.sqlite.org/c3ref/column_blob.html).
  size_t ColumnBytes(int index) {
    return static_cast<size_t>(sqlite3_column_bytes(stmt_, index));
  }

  // ColumnInRange's error. Out of line: the success path is a compare.
  absl::Status OutOfRange(int index, int64_t value) const;

  sqlite3_stmt *absl_nullable stmt_ = nullptr;
  ConnectionState *absl_nonnull state_;
  bool has_secret_ = false;  // BindSecret
  // Whether it is in the list that Connection::in_use_ begins, and the next.
  bool is_in_use_ = false;
  Statement *absl_nullable next_in_use_ = nullptr;
};

// A single SQLite connection. Move-only: exactly one Connection should own a
// given `sqlite3*` handle at a time. One thread at a time may
// use it, whichever opened it (hence SQLITE_OPEN_NOMUTEX): give each thread
// that reads beside another a Connection of its own. Nothing in this file
// assumes the default VFS.
class [[clang::annotate("bedrock::lent")]] Connection {
 public:
  Connection();
  ~Connection();

  // Runs `sql` (which must be a single statement) to completion, discarding
  // any rows it produces. For statement-less DDL/pragmas; for anything that
  // takes parameters or returns rows you care about, use Prepared() instead.
  absl::Status Exec(std::string_view sql);

  // Runs `sql` as a script of any number of `;`-separated statements (via
  // sqlite3_exec), discarding any rows they produce. Unlike Exec(), none of
  // the statements can take bound parameters -- this is meant for running
  // schema DDL (e.g. applying schema.sql) in one call, not for anything
  // parameterized.
  absl::Status ExecScript(std::string_view sql);

  // Returns a RESET, unbound (all bindings cleared) prepared statement for
  // `sql`, from this connection's statement cache. Preparing the same SQL
  // text twice returns the *same* underlying Statement -- do not hold the
  // returned pointer across another Prepared() call for the same SQL, since
  // that call will reset and clear the bindings out from under you.
  absl::StatusOr<Statement *absl_nonnull> Prepared(std::string_view sql);

  // Runs `body` inside a transaction: BEGIN IMMEDIATE, then COMMIT if it
  // returns OK, else ROLLBACK, and its status is returned. A Transaction()
  // inside another's body is a SAVEPOINT of it. `body` must not suspend, as a
  // coroutine does, nor end the transaction by SQL: a COMMIT undoes it, and
  // after that or a ROLLBACK it is not OK, and nothing of `body` is kept. No
  // caller statement or Checkpoint() runs after a failure
  // that SQLite answered by undoing the whole transaction, or while a ROLLBACK
  // has failed: the next operation on the connection (Prepared(), Exec(),
  // ExecScript(), Statement::Prepare(), Statement::Step(), or Checkpoint())
  // tries the rollback again (undo_failed_).

  // `durability` is the outermost COMMIT's: a kSync one inside a kNormal one is
  // FailedPrecondition. A connection that holds a StorageFailure() refuses an
  // outermost kSync one with it, before BEGIN: its fsync would return 0 though
  // the WAL may have a gap on disk (MakeDurable).

  // A kSync one that changed nothing may return MakeDurable()'s error. There is
  // then nothing of it to undo; the commits before it stay in the database, but
  // a power loss may undo them, and the connection holds the failure
  // (StorageFailure).
  absl::Status Transaction(absl::FunctionRef<absl::Status()> body,
                           Durability durability = Durability::kNormal);

  // Runs `body`, which only reads, inside a transaction, so that everything it
  // reads is of one state of the database, and returns its status. It takes no
  // lock that a writer waits for.

  // When it returns, the transaction has ended and every statement of the
  // connection is reset, also after a read of the file failed. So a caller can
  // make it again at once, if `body` may run twice: such a failure has the code
  // SQLITE_IOERR (GetSqliteCodeFromStatus), is not logged, and is no
  // StorageFailure(). Should SQLite lack the memory to end the transaction, the
  // next operation on the connection ends it.

  // Not OK, and what `body` changed is undone, if it wrote. Not OK either if it
  // ended the transaction by SQL or passed over a failure that did: what it
  // read after that may be of another state. (A script with a COMMIT and then a
  // BEGIN is not noticed.) FailedPrecondition inside another transaction. Not
  // for the function of a ForEachRow of the same connection, which would start
  // again from its first row.
  absl::Status ReadTransaction(absl::FunctionRef<absl::Status()> body);

  int64_t LastInsertRowId() const;
  int64_t Changes() const;
  // The rows that this connection inserted, changed or deleted since it was
  // opened, in a transaction that was rolled back too: while it stays, no row
  // changed (sqlite.org/c3ref/total_changes.html).
  int64_t TotalChanges() const;
  // True iff a transaction (started by us, or otherwise) is active.
  bool InTransaction() const;

  // Every statement stepped on this connection and every outermost
  // Transaction() begun is reported to `observer` (null: none), also a
  // statement prepared before this call or outside the statement cache.
  void set_observer(ConnectionObserver *absl_nullable observer);

  // A clean shutdown's WAL checkpoint (sqlite3_wal_checkpoint_v2,
  // SQLITE_CHECKPOINT_TRUNCATE): copies every frame into the database file
  // and truncates the WAL to zero bytes, or fails (SQLITE_BUSY, Unavailable)
  // while another connection reads. A no-op when the database is not in WAL
  // mode (an in-memory one). It fsyncs the WAL first (walCheckpoint in
  // wal.c, SQLite 3.53.4): a failure of the database's storage is held, as
  // MakeDurable's is, and returned by every later call, which copies nothing.
  absl::Status Checkpoint();

  // A durable point: fsyncs the WAL, after which every transaction committed
  // so far survives a power loss. Internal for a database with no WAL (an
  // in-memory one); a failed fsync is the sqlite3 error (EIO to the kernel)
  // and leaves CommittedSinceDurable() true. So does every later call, and
  // so does every call after a Transaction()'s COMMIT or SQLite's
  // checkpoint after a commit failed on the database's storage: no later fsync
  // of the WAL can tell whether the pages reached the disk (sqlite.cc says
  // why). The connection holds the failure for good (StorageFailure).
  absl::Status MakeDurable();

  // Until a Checkpoint(), Close() leaves a write-ahead log that a crash left
  // as it is, where the last connection to close would otherwise copy it into
  // the database file and delete it (sqlite3WalClose in wal.c, SQLite 3.53.4):
  // for a database that may turn out not to be this connection's to change.
  absl::Status LeaveWalAsFound();

  // The failure of the database's storage this connection holds (an fsync of
  // the WAL that failed, in MakeDurable, a kSync COMMIT, SQLite's
  // checkpoint after a commit or Checkpoint), still after Close(); OK while
  // there is none. Until the machine starts again, what the kernel shows of
  // the WAL may not be on the disk, so a program that opens the database
  // again meanwhile must not take it for durable.
  absl::Status StorageFailure() const;

  // Whether a transaction committed since the last MakeDurable() (or since
  // the connection opened). The commits of other connections, and all of a
  // database without a WAL, are read from SQLite's data version
  // (SQLITE_FCNTL_DATA_VERSION), where 2^32 of them look like none. A kSync
  // commit counts too, though it fsynced the WAL, so a MakeDurable() after one
  // is redundant but harmless.
  absl::StatusOr<bool> CommittedSinceDurable() const;

  ::sqlite3 *absl_nullable Get() const;

  // Finalizes cached statements and closes the underlying database. Safe to
  // call more than once. A connection that holds a failure of the cache's
  // storage (StorageFailure) closes without SQLite's checkpoint on close,
  // which would copy the WAL's frames into the database file and delete
  // the WAL (sqlite3WalClose in wal.c, SQLite 3.53.4): its files stay as
  // the failure left them, for forensics. The destructor
  // calls this and discards any error, since there is nowhere useful to
  // report it -- call Close() explicitly if you need to observe failures
  // (e.g. SQLITE_BUSY from a statement this connection didn't itself
  // cache).
  absl::Status Close();

  Connection(Connection &&) noexcept;
  Connection(const Connection &) = delete;
  Connection &operator=(Connection &&) noexcept;
  Connection &operator=(const Connection &) = delete;

 private:
  friend class Database;
  friend class Statement;
  friend struct ConnectionFactory;

  explicit Connection(::sqlite3 &db ABSL_ATTRIBUTE_LIFETIME_BOUND);

  // Builds the absl::Status for the most recent failing call on this
  // connection's handle (sqlite3_extended_errcode + sqlite3_errmsg).
  absl::Status LastErrorStatus() const;

  // Refuses caller work while a Transaction()/ReadTransaction() body's
  // transaction was undone by SQLite, or while a failed rollback is pending
  // (retrying Undo(0) outside a transaction). Every public way into SQLite
  // calls this before touching db_.
  absl::Status EnsureReady();
  absl::Status EnsureReadySlow();

  // The failure of a checkpoint, kept if it is one of the storage.
  absl::Status CheckpointFailure();

  // ReadTransaction() in its parts, for a Database, which runs more than one
  // body in a transaction. The state is that of BeginRead(). EndRead() may be
  // tried again if it is not OK.
  absl::Status BeginRead();
  absl::Status RunInRead(absl::FunctionRef<absl::Status()> body);
  absl::Status EndRead();

  // For a Database, whose commits others read beside. From now on no commit
  // copies the log, and `number` has its BeforeShown() before one can be seen.
  // Only for an only_writer, which it outlives.
  void LeaveLogToDatabase(StateNumber &number);
  // Whether a commit has found the log at its threshold, and CopyLog() has not
  // been OK since.
  bool LogIsDue() const;
  // Copies the log into the database, or is not OK. Ends each statement of this
  // connection first: SQLite copies nothing while it reads.
  absl::Status CopyLog();
  void ResetStatements();
  // ResetStatements() for those alone that Prepared() has given since the last
  // call: what it costs does not grow with the cache.
  void ResetPrepared();

  // SQLite's hooks, whose argument is the ConnectionState. The body of a
  // transaction may not commit it: what is not 0 makes that a rollback.
  static int RefuseCommitOfBody(void *absl_nonnull arg);
  static void NoteEndInBody(void *absl_nonnull arg);

  // Why this connection may not sync or checkpoint, or OK: it only reads
  // (ConnectionFactory::only_reads), or it holds a StorageFailure().
  absl::Status EnsureMaySync() const;

  // Prepared() and Exec() without EnsureReady(), for RollBack() and Undo().
  absl::StatusOr<Statement *absl_nonnull> Cached(std::string_view sql);
  absl::Status Run(std::string_view sql);

  // Rolls back the transaction (`depth` 0) or the savepoint at nesting level
  // `depth` (see Transaction()) that a failure left open.
  absl::Status RollBack(int depth);

  // RollBack(depth), and at 0 the safety level of a kNormal transaction again;
  // undo_failed_ keeps the failure of either.
  absl::Status Undo(int depth);

  // Undo(depth), its failure logged; returns `status`. Used by Transaction()
  // both when body() fails and when a successful body()'s COMMIT/RELEASE
  // itself fails -- either way, the transaction/savepoint must not be left
  // open.
  absl::Status UnwindFailedTransaction(int depth, absl::Status status);

  // Transaction() without the durability handling.
  absl::Status RunTransaction(absl::FunctionRef<absl::Status()> body);

  absl::StatusOr<uint32_t> DataVersion() const;

  ::sqlite3 *absl_nullable db_ = nullptr;
  std::unique_ptr<ConnectionState> absl_nonnull state_;
  // Owns every Statement handed out by Prepared(). unique_ptr so that
  // pointers returned by Prepared() stay valid across map rehashes.
  absl::flat_hash_map<std::string, std::unique_ptr<Statement>> statement_cache_;
  // The first of those that Prepared() has given since the last
  // ResetPrepared(): a list through them, as it needs no memory of its own.
  Statement *absl_nullable in_use_ = nullptr;
  // Number of Transaction() calls currently nested (0 = no transaction
  // open). Only Transaction() and ReadTransaction() touch this.
  int savepoint_depth_ = 0;
  // Whether the outermost open Transaction() was started with
  // Durability::kSync.
  bool sync_transaction_ = false;
  // Why a failed transaction's changes could not be undone, or a kSync one's
  // safety level, if so: SQLite needs memory to prepare ROLLBACK, and to
  // prepare it again once the schema has changed. They are then in the open
  // transaction yet, where a read would see them and a COMMIT keep them. So
  // EnsureReady() lets no caller statement or Checkpoint() run before Undo(0)
  // has rolled them back, and an enclosing Transaction() fails.
  absl::Status undo_failed_;
  // DataVersion() at the last MakeDurable(), or at the open.
  uint32_t durable_version_ = 0;

  // The state of the wal hook ConnectionFactory::Open installs (sqlite.cc):
  // the failure every later MakeDurable() returns. On the heap, so that the
  // hook's argument stays put when the Connection moves.
  std::unique_ptr<WalState> absl_nullable wal_;
};

// Opens a Connection. Nothing in Connection may assume the default VFS, so
// this is the only way to create one -- construct a ConnectionFactory naming
// the VFS (or leave vfs_name empty for the default) and call Open().
struct ConnectionFactory {
  std::string path;
  int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE;
  // Empty means the default VFS.
  std::string vfs_name = {};
  // Whether no other connection reads the database while this one is open
  // (locking_mode=EXCLUSIVE): the WAL's index is then in memory, not in a -shm
  // file whose mapping can be a SIGBUS on a full disk. Meanwhile nothing in
  // this process may close a descriptor of the database's file: Linux would
  // drop the process's fcntl(2) locks on it, and another program could copy the
  // log into the database under this connection.
  bool only_user = false;
  // As only_user, for a look that changes nothing in the database: a statement
  // that writes fails, a database in another journal mode is refused and not
  // converted, and the log is left as found (LeaveWalAsFound). A rollback
  // journal beside the database is the caller's to look for: SQLite plays it
  // back. (A connection
  // of SQLITE_OPEN_READONLY cannot take the lock that only_user needs.)
  bool only_look = false;
  // For one of several connections of which another writes: a statement that
  // writes fails, a database in another journal mode is refused and not
  // converted, and the log is left to the writer. Checkpoint(), MakeDurable()
  // and a kSync Transaction() are FailedPrecondition, and Close() copies
  // nothing, also as the last one. The kernel tells of a failed fsync once, so
  // only the connection that made it holds the failure (StorageFailure).
  bool only_reads = false;
  // For the one of several connections that writes: until its close it keeps
  // the log's two locks for a write and for a checkpoint. Others read, and
  // their writes and checkpoints are SQLITE_BUSY, in another program too.
  // Open() is Unavailable if another connection has one of the locks. As for
  // only_user, nothing in this process may close a descriptor of the -shm file:
  // Linux would drop the locks. With only_user, which has no such file, Open()
  // is FailedPrecondition.
  bool only_writer = false;

  // Opens `path` via sqlite3_open_v2 (always OR'd with SQLITE_OPEN_NOMUTEX
  // and SQLITE_OPEN_EXRESCODE) and applies these pragmas:
  // journal_mode=WAL (required for a file-backed database: FailedPrecondition
  // if SQLite keeps it in another mode; an in-memory or temporary one stays
  // in "memory" mode), synchronous=NORMAL, foreign_keys=ON,
  // temp_store=MEMORY, and no busy timeout: a lock that is not free is an
  // immediate SQLITE_BUSY (Unavailable).
  absl::StatusOr<Connection> Open() const;
};

inline constexpr std::string_view kSqliteTypeUrl =
    "rus.har.mn/bedrock/status/sqlite";

// Maps a raw sqlite3 (extended) result code to the absl::StatusCode that
// represents it.
absl::StatusCode Sqlite3ErrorCodeToCanonical(int err);

// Builds a Status from a raw sqlite3 (extended) result code alone (i.e. with
// no live connection/statement to pull sqlite3_errmsg's more detailed text
// from -- callers with one should prefer building the Status from
// sqlite3_errmsg instead). The extended code is attached as a payload under
// kSqliteTypeUrl; see GetSqliteCodeFromStatus.
absl::Status Sqlite3ErrorCodeToStatus(int err);

// Recovers the sqlite3 extended result code from a Status produced by this
// file (i.e. one with a kSqliteTypeUrl payload).
absl::StatusOr<int> GetSqliteCodeFromStatus(const absl::Status &status);

// Whether `status` is a failure of the database's own storage (its
// disk failed a read or a write, or its filesystem refused one), which
// reaches the kernel as EIO: a SQLite status whose primary code is
// SQLITE_IOERR, SQLITE_READONLY or SQLITE_CORRUPT. False for an OK status
// and for one not built here.
bool IsStorageFailure(const absl::Status &status);

// Whether `status` is SQLite's word that what the database's file holds is
// damaged. It says so too of a read that its filesystem answered with EIO
// (unixRead, SQLITE_IOERR_CORRUPTFS): the two cannot be told apart here.
bool SaysCorrupt(const absl::Status &status);
// Whether SQLite says that another connection's lock is in the way.
bool SaysLocked(const absl::Status &status);

// While it lives, notes each time that SQLite, in any connection of the
// process, asks for memory and gets none. It does not always say so to whom it
// answers: integrity_check has a page that it got no memory for among its
// findings. SQLite's allocator tells its error log (sqlite3MemMalloc and
// sqlite3MemRealloc, mem1.c, SQLite 3.53.4). One at a time, in one thread.
class OutOfMemoryWatch {
 public:
  OutOfMemoryWatch();
  OutOfMemoryWatch(const OutOfMemoryWatch &) = delete;
  OutOfMemoryWatch &operator=(const OutOfMemoryWatch &) = delete;
  OutOfMemoryWatch(OutOfMemoryWatch &&) = delete;
  OutOfMemoryWatch &operator=(OutOfMemoryWatch &&) = delete;
  ~OutOfMemoryWatch();

  // True too if it cannot tell.
  bool ran_out() const { return ran_out_; }

 private:
  bool ran_out_;
};

// Implementation details below.

template <typename T>
  requires IsOptional<T>::value
absl::Status Statement::Bind(int index, T value) {
  if (!value.has_value()) return Null(index);
  return Bind(index, *value);
}

template <typename... Args>
absl::Status Statement::BindAll(Args &&...args) {
  absl::Status status = absl::OkStatus();
  [[maybe_unused]] int index = 0;
  // Stops at the first that fails.
  static_cast<void>(
      ((status = Bind(++index, std::forward<Args>(args))).ok() && ...));
  return status;
}

template <std::same_as<int64_t> T>
T Statement::Column(int index) {
  return sqlite3_column_int64(stmt_, index);
}

template <std::same_as<int> T>
T Statement::Column(int index) {
  return sqlite3_column_int(stmt_, index);
}

template <std::same_as<uint64_t> T>
T Statement::Column(int index) {
  return std::bit_cast<uint64_t>(sqlite3_column_int64(stmt_, index));
}

template <std::same_as<double> T>
T Statement::Column(int index) {
  return sqlite3_column_double(stmt_, index);
}

template <std::same_as<std::string> T>
T Statement::Column(int index) {
  const unsigned char *text = sqlite3_column_text(stmt_, index);
  size_t len = ColumnBytes(index);
  if (text == nullptr) return std::string();
  return std::string(reinterpret_cast<const char *>(text), len);
}

template <std::same_as<std::string_view> T>
T Statement::Column(int index) {
  const unsigned char *text = sqlite3_column_text(stmt_, index);
  size_t len = ColumnBytes(index);
  if (text == nullptr) return std::string_view();
  return std::string_view(reinterpret_cast<const char *>(text), len);
}

template <std::same_as<std::vector<uint8_t>> T>
T Statement::Column(int index) {
  const void *blob = sqlite3_column_blob(stmt_, index);
  size_t len = ColumnBytes(index);
  // An empty one is null too.
  if (blob == nullptr) return std::vector<uint8_t>();
  std::span<const uint8_t> bytes =
      SpanOf(static_cast<const uint8_t *>(blob), len);
  return std::vector<uint8_t>(bytes.begin(), bytes.end());
}

template <std::integral T>
  requires(sizeof(T) < sizeof(int64_t))
absl::StatusOr<T> Statement::ColumnInRange(int index) {
  int64_t value = sqlite3_column_int64(stmt_, index);
  // std::in_range takes no bool.
  bool in_range = false;
  if constexpr (std::same_as<T, bool>) {
    in_range = value == 0 || value == 1;
  } else {
    in_range = std::in_range<T>(value);
  }
  if (!in_range) return OutOfRange(index, value);
  return static_cast<T>(value);
}

template <typename T>
  requires IsOptional<T>::value
T Statement::Column(int index) {
  if (ColumnIsNull(index)) return std::nullopt;
  return Column<typename IsOptional<T>::Value>(index);
}

}  // namespace bedrock::sqlite3

namespace bedrock {

template <>
struct Guarantee<&sqlite3::Sqlite3ErrorCodeToCanonical> {
  // Which codes each answer is for.
  static bool Allows(int err, absl::StatusCode answer) {
    // source: https://www.sqlite.org/rescode.html: the low byte of an extended
    // code is its primary code.
    constexpr int kPrimaryCodeBits = 0xFF;
    auto is = [primary = err & kPrimaryCodeBits](auto... codes) {
      return (... || (primary == codes));
    };
    bool is_there_already =
        err == SQLITE_CONSTRAINT_UNIQUE || err == SQLITE_CONSTRAINT_PRIMARYKEY;
    switch (answer) {
      case absl::StatusCode::kOk:
        return is(SQLITE_OK, SQLITE_ROW, SQLITE_DONE);
      case absl::StatusCode::kUnavailable:
        return is(SQLITE_BUSY, SQLITE_LOCKED, SQLITE_CANTOPEN, SQLITE_IOERR,
                  SQLITE_READONLY);
      case absl::StatusCode::kNotFound:
        return is(SQLITE_NOTFOUND);
      case absl::StatusCode::kInvalidArgument:
        return is(SQLITE_RANGE, SQLITE_MISMATCH);
      case absl::StatusCode::kResourceExhausted:
        return is(SQLITE_FULL, SQLITE_NOMEM);
      case absl::StatusCode::kAlreadyExists:
        return is_there_already;
      case absl::StatusCode::kFailedPrecondition:
        return is(SQLITE_CONSTRAINT) && !is_there_already;
      case absl::StatusCode::kInternal:
        return !is(SQLITE_OK, SQLITE_ROW, SQLITE_DONE, SQLITE_BUSY,
                   SQLITE_LOCKED, SQLITE_CANTOPEN, SQLITE_IOERR,
                   SQLITE_READONLY, SQLITE_NOTFOUND, SQLITE_RANGE,
                   SQLITE_MISMATCH, SQLITE_FULL, SQLITE_NOMEM,
                   SQLITE_CONSTRAINT);
      default:
        return false;
    }
  }
};

}  // namespace bedrock

// Code in namespace dcfs writes sqlite3::Connection. A using-directive would
// not do: the library's own type ::sqlite3 would be as near.
namespace dcfs {
namespace sqlite3 = ::bedrock::sqlite3;
}  // namespace dcfs

#endif  // BEDROCK_SQLITE_H_
