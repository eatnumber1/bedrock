// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/sqlite.h"

#include <algorithm>
#include <bit>
#include <cerrno>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/base/optimization.h"
#include "absl/cleanup/cleanup.h"
#include "absl/container/flat_hash_map.h"
#include "absl/functional/function_ref.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_builder.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/cord.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "bedrock/ret_check.h"
#include "bedrock/sqlite_state_number.h"
#include "bedrock/status.h"
#include "sqlite3.h"

namespace bedrock::sqlite3 {

namespace {

// The bits of a sqlite3 extended result code that are its primary result code:
// the low byte (https://www.sqlite.org/rescode.html, "Primary Result Codes
// versus Extended Result Codes").
constexpr int kPrimaryCodeBits = 0xFF;

// Whether a (nonzero) sqlite3 extended result code is a failure of the
// database's own storage: its disk, its filesystem gone read-only after an
// aborted journal (SQLITE_READONLY), or a read its filesystem refused, which
// SQLite reports as a corrupt database (unixRead returns a pread's EIO as
// SQLITE_IOERR_CORRUPTFS, which sqlite3VdbeExec turns into SQLITE_CORRUPT;
// SQLite 3.53.4). A database that is corrupt cannot be told from that, so it
// is one too.
constexpr bool StorageFailed(int extended_code) {
  switch (extended_code & kPrimaryCodeBits) {
    case SQLITE_IOERR:
    case SQLITE_READONLY:
    case SQLITE_CORRUPT:
      return true;
    default:
      return false;
  }
}

// Builds the Status for a (nonzero) sqlite3 extended result code, with
// `message` (typically from sqlite3_errmsg) as the Status's message and the
// extended code attached as a payload (see GetSqliteCodeFromStatus).
absl::Status MakeSqliteStatus(int extended_code, std::string_view message) {
  // SQLite has the text of any constraint.
  if (extended_code == SQLITE_CONSTRAINT_COMMITHOOK) {
    message = "the body of a transaction may not end its transaction";
  }
  absl::Status status(Sqlite3ErrorCodeToCanonical(extended_code), message);
  status.SetPayload(kSqliteTypeUrl, absl::Cord(absl::StrCat(extended_code)));
  // A failure of the database's own storage is EIO to the kernel, not
  // what the code table gives UNAVAILABLE (EAGAIN: retry), which is right
  // for BUSY and LOCKED only, or INTERNAL (ELIBBAD) for CORRUPT. The status
  // keeps its code (callers that retry on UNAVAILABLE still see it); the
  // errno payload is what StatusToErrno reads first.
  if (StorageFailed(extended_code)) {
    status.SetPayload(kErrnoTypeUrl, absl::Cord(ErrnoToErrorName(EIO)));
    // The program's own database failed, not a call that it forwards for
    // somebody (ProducedByDcfs).
    status.SetPayload(kOriginTypeUrl, absl::Cord("dcfs"));
  }
  // Not a full disk's ENOSPC, RESOURCE_EXHAUSTED's own.
  if ((extended_code & kPrimaryCodeBits) == SQLITE_NOMEM) {
    status.SetPayload(kErrnoTypeUrl, absl::Cord(ErrnoToErrorName(ENOMEM)));
  }
  return status;
}

// SQLITE_TRANSIENT: sqlite3.h defines it as a C-style cast of -1 to the
// destructor type, the value that tells sqlite3_bind_text64 and
// sqlite3_bind_blob64 to copy the bytes before they return.
sqlite3_destructor_type Transient() {
  return std::bit_cast<sqlite3_destructor_type>(intptr_t{-1});
}

// What sqlite3_step gave, for the verbose log.
std::string_view StepResultName(int rc) {
  if (rc == SQLITE_ROW) return "row";
  if (rc == SQLITE_DONE) return "done";
  return sqlite3_errstr(rc);
}

}  // namespace

ConnectionObserver::~ConnectionObserver() = default;

absl::StatusCode Sqlite3ErrorCodeToCanonical(int err) {
  // With SQLITE_OPEN_EXRESCODE (always set by ConnectionFactory::Open), `err`
  // may be an extended result code.
  switch (err & kPrimaryCodeBits) {
    case SQLITE_OK:
    case SQLITE_ROW:
    case SQLITE_DONE:
      return absl::StatusCode::kOk;
    case SQLITE_BUSY:
    case SQLITE_LOCKED:
      return absl::StatusCode::kUnavailable;
    case SQLITE_NOTFOUND:
      return absl::StatusCode::kNotFound;
    case SQLITE_MISUSE:
      return absl::StatusCode::kInternal;
    case SQLITE_RANGE:
    case SQLITE_MISMATCH:
      return absl::StatusCode::kInvalidArgument;
    case SQLITE_FULL:
    case SQLITE_NOMEM:
      return absl::StatusCode::kResourceExhausted;
    case SQLITE_CANTOPEN:
    case SQLITE_IOERR:
    case SQLITE_READONLY:
      return absl::StatusCode::kUnavailable;
    case SQLITE_CONSTRAINT:
      switch (err) {
        case SQLITE_CONSTRAINT_UNIQUE:
        case SQLITE_CONSTRAINT_PRIMARYKEY:
          return absl::StatusCode::kAlreadyExists;
        default:
          return absl::StatusCode::kFailedPrecondition;
      }
    default:
      return absl::StatusCode::kInternal;
  }
}

absl::Status Sqlite3ErrorCodeToStatus(int err) {
  if (err == SQLITE_OK) return absl::OkStatus();
  return MakeSqliteStatus(err, sqlite3_errstr(err));
}

absl::StatusOr<int> GetSqliteCodeFromStatus(const absl::Status &status) {
  std::optional<absl::Cord> payload = status.GetPayload(kSqliteTypeUrl);
  if (!payload) {
    return NotFoundErrorBuilder()
           << "Cannot get sqlite code from Status: no payload in Status: "
           << status;
  }
  int code = 0;
  if (!absl::SimpleAtoi(std::string(*payload), &code)) {
    return InternalErrorBuilder()
           << "Malformed sqlite status payload: " << *payload;
  }
  return code;
}

bool IsStorageFailure(const absl::Status &status) {
  absl::StatusOr<int> code = GetSqliteCodeFromStatus(status);
  return code.ok() && StorageFailed(*code);
}

bool SaysCorrupt(const absl::Status &status) {
  absl::StatusOr<int> code = GetSqliteCodeFromStatus(status);
  return code.ok() && ((*code & kPrimaryCodeBits) == SQLITE_CORRUPT ||
                       (*code & kPrimaryCodeBits) == SQLITE_NOTADB);
}

bool SaysLocked(const absl::Status &status) {
  absl::StatusOr<int> code = GetSqliteCodeFromStatus(status);
  return code.ok() && ((*code & kPrimaryCodeBits) == SQLITE_BUSY ||
                       (*code & kPrimaryCodeBits) == SQLITE_LOCKED);
}

namespace {

// SQLite's error log (SQLITE_CONFIG_LOG) while an OutOfMemoryWatch lives.
void NoteOutOfMemory(void *absl_nonnull ran_out, int code,
                     const char *absl_nullable /*message*/) {
  if ((code & kPrimaryCodeBits) == SQLITE_NOMEM) {
    *static_cast<bool *>(ran_out) = true;
  }
}

}  // namespace

// (The log may be set at any time: sqlite3_config, mAnytimeConfigOption.)
OutOfMemoryWatch::OutOfMemoryWatch()
    : ran_out_(sqlite3_config(SQLITE_CONFIG_LOG, &NoteOutOfMemory,
                              static_cast<void *>(&ran_out_)) != SQLITE_OK) {}

OutOfMemoryWatch::~OutOfMemoryWatch() {
  sqlite3_config(SQLITE_CONFIG_LOG, nullptr, nullptr);
}

// Heap-allocated state shared between a Connection and every Statement
// prepared against it. Its address stays put when the Connection moves, while
// `connection` tracks the owning Connection.
struct ConnectionState {
  ConnectionObserver *absl_nullable observer = nullptr;
  Connection *absl_nullable connection = nullptr;
  // Whether the last outermost transaction was rolled back while its body ran.
  bool ended_in_body = false;
};

namespace {

// Of a default-constructed Statement() with no owning Connection.
ConnectionState g_no_state = {};

}  // namespace

// --- Statement --------------------------------------------------------

Statement::Statement() : state_(&g_no_state) {}

Statement::Statement(sqlite3_stmt &stmt, ConnectionState &state)
    : stmt_(&stmt), state_(&state) {}

Statement::Statement(Statement &&o) noexcept : Statement() {
  *this = std::move(o);
}

Statement &Statement::operator=(Statement &&o) noexcept {
  using std::swap;
  swap(stmt_, o.stmt_);
  swap(has_secret_, o.has_secret_);
  swap(state_, o.state_);
  return *this;
}

Statement::~Statement() {
  if (stmt_ == nullptr) return;
  // sqlite3_finalize's return code just mirrors the error (if any) of the
  // statement's last Step(), which was already surfaced to the caller from
  // Step() itself; nothing new to report here, and destructors can't return
  // errors anyway.
  sqlite3_finalize(stmt_);
}

absl::StatusOr<Statement> Statement::Prepare(Connection &db,
                                             std::string_view sql,
                                             unsigned int flags) {
  RETURN_IF_ERROR(db.EnsureReady());
  return PrepareUnchecked(db, sql, flags);
}

absl::StatusOr<Statement> Statement::PrepareUnchecked(Connection &db,
                                                      std::string_view sql,
                                                      unsigned int flags) {
  sqlite3_stmt *stmt = nullptr;
  const char *tail = nullptr;
  int rc = sqlite3_prepare_v3(
      db.Get(), sql.data(), static_cast<int>(sql.size()), flags, &stmt, &tail);
  if (rc != SQLITE_OK) {
    return absl::StatusBuilder(db.LastErrorStatus())
           << "while preparing SQL: " << sql;
  }
  RET_CHECK_NE(stmt, nullptr);
  if (tail != std::to_address(sql.end())) {
    // Statement::Prepare only prepares a single SQL statement.
    sqlite3_finalize(stmt);
    return InvalidArgumentErrorBuilder()
           << "Extra SQL text after first statement: " << tail;
  }
  return Statement(*stmt, *db.state_);
}

absl::Status Statement::StatusFromRc(int rc) const {
  if (rc == SQLITE_OK) return absl::OkStatus();
  ::sqlite3 *db = sqlite3_db_handle(stmt_);
  if (db == nullptr) return Sqlite3ErrorCodeToStatus(rc);
  int code = sqlite3_extended_errcode(db);
  return MakeSqliteStatus(code, sqlite3_errmsg(db));
}

absl::Status Statement::Reset() { return StatusFromRc(sqlite3_reset(stmt_)); }

absl::Status Statement::ClearBindings() {
  return StatusFromRc(sqlite3_clear_bindings(stmt_));
}

absl::Status Statement::Bind(int index, int64_t value) {
  return StatusFromRc(sqlite3_bind_int64(stmt_, index, value));
}

absl::Status Statement::Bind(int index, int value) {
  return Bind(index, static_cast<int64_t>(value));
}

absl::Status Statement::Bind(int index, uint64_t value) {
  return Bind(index, std::bit_cast<int64_t>(value));
}

absl::Status Statement::Bind(int index, double value) {
  return StatusFromRc(sqlite3_bind_double(stmt_, index, value));
}

absl::Status Statement::Bind(int index, bool value) {
  return Bind(index, value ? int64_t{1} : int64_t{0});
}

absl::Status Statement::Bind(int index, std::string_view value) {
  // A NULL third argument to sqlite3_bind_text64 binds SQL NULL regardless
  // of length, so route empty (but non-NULL) values through a valid,
  // never-dereferenced (length 0) pointer to bind an empty string instead.
  static constexpr char kEmpty = '\0';
  const char *ptr = value.empty() ? &kEmpty : value.data();
  return StatusFromRc(sqlite3_bind_text64(stmt_, index, ptr, value.size(),
                                          Transient(), SQLITE_UTF8));
}

absl::Status Statement::Bind(int index, std::span<const uint8_t> value) {
  // See Bind(string_view) above -- same NULL-pointer-means-NULL hazard.
  static constexpr uint8_t kEmpty = 0;
  const void *ptr =
      value.empty() ? static_cast<const void *>(&kEmpty) : value.data();
  return StatusFromRc(
      sqlite3_bind_blob64(stmt_, index, ptr, value.size(), Transient()));
}

absl::Status Statement::BindSecret(int index, std::span<const uint8_t> value) {
  has_secret_ = true;
  return Bind(index, value);
}

absl::Status Statement::Bind(int index, std::nullopt_t) { return Null(index); }

absl::Status Statement::Null(int index) {
  return StatusFromRc(sqlite3_bind_null(stmt_, index));
}

absl::Status Statement::OutOfRange(int index, int64_t value) const {
  return InvalidArgumentErrorBuilder()
         << "column "
         // NULL if SQLite ran out of memory.
         << absl::NullSafeStringView(sqlite3_column_name(stmt_, index)) << ": "
         << value << " is out of range";
}

bool Statement::ColumnIsNull(int index) {
  return sqlite3_column_type(stmt_, index) == SQLITE_NULL;
}

int Statement::StepRaw() {
  if (ConnectionObserver *observer = state_->observer) {
    observer->SqliteStep(Sql());
  }
  return sqlite3_step(stmt_);
}

absl::StatusOr<bool> Statement::Step() {
  if (Connection *conn = state_->connection) {
    RETURN_IF_ERROR(conn->EnsureReady());
  }
  VLOG(3) << "sqlite3_step: "
          << (has_secret_ ? std::string(Sql()) : ExpandedSql());
  int rc = StepRaw();
  VLOG(3) << "sqlite3_step: -> " << StepResultName(rc);
  if (rc == SQLITE_ROW) return true;
  if (rc == SQLITE_DONE) return false;
  return StatusFromRc(rc);
}

absl::Status Statement::RunUnchecked() {
  absl::Cleanup reset_when_done = [this] { sqlite3_reset(stmt_); };
  int rc = StepRaw();
  if (rc == SQLITE_DONE) return absl::OkStatus();
  return StatusFromRc(rc);
}

absl::Status Statement::ForEachRow(
    absl::FunctionRef<absl::Status(Statement &)> fn) {
  // It fails only as the last step did, whose failure is returned.
  absl::Cleanup reset_when_done = [this] { sqlite3_reset(stmt_); };
  while (true) {
    ASSIGN_OR_RETURN(bool has_row, Step());
    if (!has_row) return absl::OkStatus();
    RETURN_IF_ERROR(fn(*this));
  }
}

absl::Status Statement::ExecuteOnce() {
  // As in ForEachRow.
  absl::Cleanup reset_when_done = [this] { sqlite3_reset(stmt_); };
  ASSIGN_OR_RETURN(bool has_row, Step());
  RET_CHECK(!has_row)
      << "ExecuteOnce: statement produced a row (expected none): " << Sql();
  return absl::OkStatus();
}

std::string_view Statement::Sql() const {
  const char *sql = sqlite3_sql(stmt_);
  return sql != nullptr ? std::string_view(sql) : std::string_view();
}

std::string Statement::ExpandedSql() const {
  char *sql = sqlite3_expanded_sql(stmt_);
  if (sql == nullptr) return {};
  absl::Cleanup free_sql([sql] { sqlite3_free(sql); });
  return {sql};
}

sqlite3_stmt *absl_nullable Statement::Get() const { return stmt_; }

// --- Connection ---------------------------------------------------------

namespace {

// Puts the database in WAL mode, or, if `only_ask`, asks for its mode. That
// is through the PRAGMA's table: SQLite calls PRAGMA journal_mode a write
// (sqlite3_stmt_readonly) even when it only asks, and this asks of "main" only.
absl::StatusOr<std::string> JournalMode(Connection &conn, bool only_ask) {
  ASSIGN_OR_RETURN(
      Statement mode,
      Statement::Prepare(
          conn, only_ask ? "SELECT journal_mode FROM pragma_journal_mode"
                         : "PRAGMA journal_mode=WAL"));
  ASSIGN_OR_RETURN(bool has_row, mode.Step());
  RET_CHECK(has_row) << "PRAGMA journal_mode returned no row";
  return mode.Column<std::string>(0);
}

// The methods of a database's file whose connection keeps the log's locks for a
// write and for a checkpoint (ConnectionFactory::only_writer). SQLite asks for
// them around each write and each checkpoint, and here they are left out of
// what it asks for: the connection has them from KeepLocks() on.
struct KeptLocks : sqlite3_io_methods {
  const sqlite3_io_methods *absl_nullable of_file = nullptr;
  // LeaveLogToDatabase()'s, for TellBeforeShown().
  StateNumber *absl_nullable number = nullptr;
  // Whether a COMMIT runs.
  bool commits = false;
};

// WAL_WRITE_LOCK and WAL_CKPT_LOCK, the first two of the locks (wal.c, SQLite
// 3.53.4; https://sqlite.org/walformat.html#wal_locks).
constexpr int kKeptLocks = 2;

const sqlite3_io_methods &MethodsOfFile(sqlite3_file &file) {
  return *static_cast<const KeptLocks *>(file.pMethods)->of_file;
}

// Recovery asks for the checkpoint's lock and the next in one call
// (walIndexRecover), so a range is cut and not dropped.
int LockButKept(sqlite3_file *absl_nonnull file, int offset, int count,
                int flags) {
  int kept = std::clamp(kKeptLocks - offset, 0, count);
  if (kept == count) return SQLITE_OK;
  return MethodsOfFile(*file).xShmLock(file, offset + kept, count - kept,
                                       flags);
}

// SQLite calls it between the two copies of the log's header that it writes for
// a commit (walIndexWriteHdr in wal.c, SQLite 3.53.4), after the fsync of the
// commit. No reader takes a header before both copies are the same
// (walIndexTryHdr). It also calls it where nothing is shown, which does no
// harm.
void TellBeforeShown(sqlite3_file *absl_nonnull file) {
  const auto &kept = *static_cast<const KeptLocks *>(file->pMethods);
  if (kept.commits) kept.number->BeforeShown();
  kept.of_file->xShmBarrier(file);
}

// Gives the locks back first. unixShmUnmap does not: they would stay until the
// last connection of the process closes the file. As SQLite's own unlocking
// (walUnlockExclusive), it has no use for the result.
int UnmapAndGiveBack(sqlite3_file *absl_nonnull file, int delete_file) {
  file->pMethods = &MethodsOfFile(*file);
  (void)file->pMethods->xShmLock(file, 0, kKeptLocks,
                                 SQLITE_SHM_UNLOCK | SQLITE_SHM_EXCLUSIVE);
  return file->pMethods->xShmUnmap(file, delete_file);
}

}  // namespace

// The wal hook's state (CheckpointAfterCommit's argument).
struct WalState {
  // The WAL size, in frames, from which a commit is followed by a
  // checkpoint: SQLite's own autocheckpoint's, read at the open.
  int autocheckpoint_frames = 0;
  // A failure of the database's storage in an fsync of the WAL (or a
  // checkpoint's of the database file), which every later MakeDurable()
  // returns; OK while there is none.
  absl::Status failure = absl::OkStatus();
  // Whether a commit has written frames to the main database's WAL since the
  // last outermost kSync Transaction() began.
  bool wrote_frames = false;
  // Whether one has since the last MakeDurable() that was OK, or the open.
  bool committed_since_durable = false;
  // ConnectionFactory::only_reads.
  bool only_reads = false;
  // ConnectionFactory::only_writer: the methods of the database's file.
  KeptLocks kept_locks = {};
  // LeaveLogToDatabase()'s, and LogIsDue()'s.
  bool is_left = false;
  bool is_due = false;
};

// Out of line: ConnectionState and WalState are complete only here.
Connection::Connection()
    : state_(std::make_unique<ConnectionState>(
          ConnectionState{.connection = this})) {}

Connection::Connection(::sqlite3 &db)
    : db_(&db),
      state_(std::make_unique<ConnectionState>(
          ConnectionState{.connection = this})) {}

Connection::Connection(Connection &&o) noexcept : Connection() {
  *this = std::move(o);
}

Connection &Connection::operator=(Connection &&o) noexcept {
  using std::swap;
  swap(db_, o.db_);
  swap(state_, o.state_);
  state_->connection = this;
  o.state_->connection = &o;
  swap(statement_cache_, o.statement_cache_);
  swap(in_use_, o.in_use_);
  swap(savepoint_depth_, o.savepoint_depth_);
  swap(sync_transaction_, o.sync_transaction_);
  swap(undo_failed_, o.undo_failed_);
  swap(durable_version_, o.durable_version_);
  swap(wal_, o.wal_);
  return *this;
}

Connection::~Connection() {
  LogIfFailed(Close(), "the memory and the locks of a database left open");
}

::sqlite3 *absl_nullable Connection::Get() const { return db_; }

absl::Status Connection::LastErrorStatus() const {
  int code = sqlite3_extended_errcode(db_);
  return MakeSqliteStatus(code, sqlite3_errmsg(db_));
}

absl::Status Connection::Close() {
  if (db_ == nullptr) return absl::OkStatus();
  if (!StorageFailure().ok()) {
    // SQLITE_DBCONFIG_NO_CKPT_ON_CLOSE takes an int (1: on) and an int* to
    // report the setting (null: not wanted); sqlite3_db_config fails only
    // for an op it does not know.
    RET_CHECK_EQ(sqlite3_db_config(db_, SQLITE_DBCONFIG_NO_CKPT_ON_CLOSE, 1,
                                   static_cast<int *>(nullptr)),
                 SQLITE_OK);
  }
  // Finalize every statement we cached before closing, so sqlite3_close
  // doesn't fail with SQLITE_BUSY because of our own outstanding statements.
  in_use_ = nullptr;
  statement_cache_.clear();
  int rc = sqlite3_close(db_);
  if (rc != SQLITE_OK) {
    // The handle is still open and usable when sqlite3_close fails (e.g.
    // something outside our own cache -- a backup object, say -- still
    // references it); leave db_ set so a retried Close() can try again
    // rather than silently leaking it.
    return LastErrorStatus();
  }
  db_ = nullptr;
  state_->observer = nullptr;
  return absl::OkStatus();
}

absl::Status Connection::Checkpoint() {
  RETURN_IF_ERROR(EnsureReady());
  // As after a commit (CheckpointAfterCommit).
  RETURN_IF_ERROR(EnsureMaySync());
  if (sqlite3_wal_checkpoint_v2(db_, /*zDb=*/nullptr,
                                SQLITE_CHECKPOINT_TRUNCATE,
                                /*pnLog=*/nullptr,
                                /*pnCkpt=*/nullptr) != SQLITE_OK) {
    return CheckpointFailure();
  }
  // LeaveWalAsFound's end: what the WAL holds now is this connection's.
  sqlite3_db_config(db_, SQLITE_DBCONFIG_NO_CKPT_ON_CLOSE, 0,
                    static_cast<int *>(nullptr));
  return absl::OkStatus();
}

absl::Status Connection::CheckpointFailure() {
  absl::Status failed = LastErrorStatus();
  // Its fsync of the WAL, or of the database file, failed: no later fsync can
  // tell whether the pages reached the disk (MakeDurable).
  if (IsStorageFailure(failed)) wal_->failure = failed;
  return failed;
}

void Connection::LeaveLogToDatabase(StateNumber &number) {
  wal_->is_left = true;
  wal_->kept_locks.number = &number;
  wal_->kept_locks.xShmBarrier = TellBeforeShown;
}

bool Connection::LogIsDue() const { return wal_->is_due; }

absl::Status Connection::CopyLog() {
  RETURN_IF_ERROR(EnsureReady());
  RETURN_IF_ERROR(EnsureMaySync());
  ResetStatements();
  int in_log = 0;
  int copied = 0;
  // It waits for no lock.
  if (sqlite3_wal_checkpoint_v2(db_, "main", SQLITE_CHECKPOINT_PASSIVE, &in_log,
                                &copied) != SQLITE_OK) {
    return CheckpointFailure();
  }
  if (copied < in_log) {
    return FailedPreconditionErrorBuilder()
           << "another connection reads the database's log: " << copied << " of "
           << in_log << " frames are copied";
  }
  wal_->is_due = false;
  return absl::OkStatus();
}

void Connection::ResetStatements() {
  for (sqlite3_stmt *stmt = sqlite3_next_stmt(db_, nullptr); stmt != nullptr;
       stmt = sqlite3_next_stmt(db_, stmt)) {
    // It mirrors the failure of the last step, which the caller had.
    sqlite3_reset(stmt);
  }
}

void Connection::ResetPrepared() {
  while (in_use_ != nullptr) {
    Statement &stmt = *in_use_;
    // As above.
    sqlite3_reset(stmt.Get());
    stmt.is_in_use_ = false;
    in_use_ = stmt.next_in_use_;
  }
}

absl::Status Connection::LeaveWalAsFound() {
  // It leaves any log, also one that is empty yet.
  if (wal_ != nullptr && wal_->only_reads) return absl::OkStatus();
  sqlite3_file *wal = nullptr;
  RET_CHECK_EQ(sqlite3_file_control(db_, "main", SQLITE_FCNTL_JOURNAL_POINTER,
                                    static_cast<void *>(&wal)),
               SQLITE_OK);
  // An in-memory database has none.
  if (wal->pMethods == nullptr) return absl::OkStatus();
  sqlite3_int64 size = 0;
  RET_CHECK_EQ(wal->pMethods->xFileSize(wal, &size), SQLITE_OK);
  // An empty one is this connection's own: it goes at the close.
  int keep = size == 0 ? 0 : 1;
  RET_CHECK_EQ(sqlite3_db_config(db_, SQLITE_DBCONFIG_NO_CKPT_ON_CLOSE, keep,
                                 static_cast<int *>(nullptr)),
               SQLITE_OK);
  return absl::OkStatus();
}

absl::Status Connection::StorageFailure() const {
  // A default-constructed or moved-from connection has none.
  return wal_ == nullptr ? absl::OkStatus() : wal_->failure;
}

absl::Status Connection::EnsureMaySync() const {
  if (wal_->only_reads) {
    return FailedPreconditionErrorBuilder()
           << "this connection only reads: the one that writes syncs the log";
  }
  return StorageFailure();
}

absl::Status Connection::MakeDurable() {
  // sqlite3_db_filename is "" for an in-memory or temporary database;
  // ConnectionFactory::Open puts every other one in WAL mode.
  const char *filename = sqlite3_db_filename(db_, "main");
  RET_CHECK(filename != nullptr && filename[0] != '\0')
      << "only a file-backed database has a WAL to make durable";
  // SQLITE_FCNTL_JOURNAL_POINTER gives the sqlite3_file of a database's
  // journal, which in WAL mode is the write-ahead log
  // (https://sqlite.org/c3ref/c_fcntl_begin_atomic_write.html). Callers ask
  // CommittedSinceDurable() first, and the commit it saw opened the WAL.
  sqlite3_file *wal = nullptr;
  RET_CHECK_EQ(sqlite3_file_control(db_, "main", SQLITE_FCNTL_JOURNAL_POINTER,
                                    static_cast<void *>(&wal)),
               SQLITE_OK);
  RET_CHECK(wal != nullptr && wal->pMethods != nullptr)
      << "a commit since the last durable point opened the WAL";
  // An earlier failure, this function's or a checkpoint's, cannot be
  // repaired by fsyncing again (below), so it is every durable point's
  // from then on.
  RETURN_IF_ERROR(EnsureMaySync());
  // Why this fsync is enough: COMMIT has written its frames to the WAL, and
  // recovery keeps every frame up to the last commit frame whose checksum chain
  // is intact (https://sqlite.org/fileformat2.html#walformat). The header of a
  // restarted WAL was fsynced when written (walFrames in wal.c, SQLite 3.53.4).

  // Why no fsync after a failed one is: Linux reports a writeback error once
  // (Documentation/filesystems/vfs.rst, "Handling errors during writeback",
  // v7.3-rc7), and the pages may never reach the disk (ext4_finish_bio in
  // fs/ext4/page-io.c does not dirty them again): recovery stops at that gap.
  // SQLITE_SYNC_NORMAL is what SQLite's own syncs of the WAL pass.
  if (int rc = wal->pMethods->xSync(wal, SQLITE_SYNC_NORMAL); rc != SQLITE_OK) {
    wal_->failure = absl::StatusBuilder(Sqlite3ErrorCodeToStatus(rc))
                    << "fsync of the database's WAL";
    return wal_->failure;
  }
  ASSIGN_OR_RETURN(durable_version_, DataVersion());
  wal_->committed_since_durable = false;
  return absl::OkStatus();
}

absl::StatusOr<bool> Connection::CommittedSinceDurable() const {
  // The version comes around after 2^32 commits, so it is asked only about what
  // the hook does not see: a database without a WAL, and other connections.
  if (wal_->committed_since_durable) return true;
  ASSIGN_OR_RETURN(uint32_t version, DataVersion());
  return version != durable_version_;
}

absl::StatusOr<uint32_t> Connection::DataVersion() const {
  unsigned int version = 0;
  int rc =
      sqlite3_file_control(db_, "main", SQLITE_FCNTL_DATA_VERSION, &version);
  RET_CHECK_EQ(rc, SQLITE_OK) << "every connection has a main database";
  return version;
}

absl::Status Connection::EnsureReady() {
  if (ABSL_PREDICT_TRUE(savepoint_depth_ == 0 && undo_failed_.ok())) {
    return absl::OkStatus();
  }
  return EnsureReadySlow();
}

ABSL_ATTRIBUTE_NOINLINE absl::Status Connection::EnsureReadySlow() {
  // SQLite answers some failures by rolling the whole transaction back
  // (SQLITE_FULL, SQLITE_NOMEM, an I/O error, a trigger's RAISE(ROLLBACK):
  // https://sqlite.org/lang_transaction.html, "Response To Errors Within A
  // Transaction"). In a body that passes over one, each later statement would
  // be a transaction of its own, and stay.
  if (savepoint_depth_ > 0 && !InTransaction()) {
    return InternalErrorBuilder()
           << "a failure has undone the whole transaction";
  }
  if (!undo_failed_.ok()) {
    if (savepoint_depth_ > 0) return undo_failed_;
    RETURN_IF_ERROR(Undo(/*depth=*/0));
  }
  return absl::OkStatus();
}

int Connection::RefuseCommitOfBody(void *absl_nonnull arg) {
  const auto &state = *static_cast<const ConnectionState *>(arg);
  return state.connection->savepoint_depth_ > 0 ? 1 : 0;
}

void Connection::NoteEndInBody(void *absl_nonnull arg) {
  auto &state = *static_cast<ConnectionState *>(arg);
  if (state.connection->savepoint_depth_ > 0) state.ended_in_body = true;
}

absl::Status Connection::Run(std::string_view sql) {
  ASSIGN_OR_RETURN(Statement * stmt, Cached(sql));
  return stmt->RunUnchecked();
}

absl::Status Connection::Exec(std::string_view sql) {
  ASSIGN_OR_RETURN(Statement * stmt, Prepared(sql));
  return stmt->ForEachRow([](Statement &) { return absl::OkStatus(); });
}

absl::Status Connection::ExecScript(std::string_view sql) {
  RETURN_IF_ERROR(EnsureReady());
  char *errmsg = nullptr;
  int rc = sqlite3_exec(db_, std::string(sql).c_str(), /*callback=*/nullptr,
                        /*arg=*/nullptr, &errmsg);
  absl::Cleanup free_errmsg = [&errmsg] {
    if (errmsg != nullptr) sqlite3_free(errmsg);
  };
  if (rc == SQLITE_OK) return absl::OkStatus();
  // sqlite3_exec's own errmsg out-param is a separately-allocated copy of
  // essentially the same text sqlite3_errmsg(db_) would give (used by
  // LastErrorStatus() below) -- included too since it sometimes has more
  // context (e.g. which statement in the script failed).
  return absl::StatusBuilder(LastErrorStatus())
         << "sqlite3_exec: " << absl::NullSafeStringView(errmsg);
}

absl::StatusOr<Statement *> Connection::Prepared(std::string_view sql) {
  RETURN_IF_ERROR(EnsureReady());
  ASSIGN_OR_RETURN(Statement * stmt, Cached(sql));
  if (!stmt->is_in_use_) {
    stmt->is_in_use_ = true;
    stmt->next_in_use_ = std::exchange(in_use_, stmt);
  }
  return stmt;
}

absl::StatusOr<Statement *> Connection::Cached(std::string_view sql) {
  if (auto it = statement_cache_.find(sql); it != statement_cache_.end()) {
    Statement &stmt = *it->second;
    RETURN_IF_ERROR(stmt.Reset());
    RETURN_IF_ERROR(stmt.ClearBindings());
    return &stmt;
  }

  // Else the statements kept here fill the memory that SQLite sets aside for a
  // connection (its lookaside), and each later run of one goes to malloc.
  ASSIGN_OR_RETURN(Statement new_stmt,
                   Statement::PrepareUnchecked(*this, sql,
                                               SQLITE_PREPARE_PERSISTENT));
  auto owned = std::make_unique<Statement>(std::move(new_stmt));
  Statement *raw = owned.get();
  statement_cache_.emplace(std::string(sql), std::move(owned));
  return raw;
}

absl::Status Connection::Transaction(absl::FunctionRef<absl::Status()> body,
                                     Durability durability) {
  if (durability == Durability::kNormal || savepoint_depth_ > 0) {
    if (durability == Durability::kSync && !sync_transaction_) {
      return FailedPreconditionErrorBuilder()
             << "Connection::Transaction: a Durability::kSync transaction "
                "cannot nest inside a kNormal one (only the outermost COMMIT "
                "is synced)";
    }
    return RunTransaction(body);
  }
  // Its COMMIT's fsync of the WAL would return 0 whether or
  // not the frames before it reached the disk (MakeDurable).
  RETURN_IF_ERROR(EnsureMaySync());
  // The safety level can only change outside a transaction (sqlite3.c:
  // "Safety level may not be changed inside a transaction").
  RETURN_IF_ERROR(Exec("PRAGMA synchronous=FULL"));
  sync_transaction_ = true;
  wal_->wrote_frames = false;
  absl::Status status = RunTransaction(body);
  sync_transaction_ = false;
  // It is refused while a transaction that could not be undone is open.
  undo_failed_.Update(Run("PRAGMA synchronous=NORMAL"));
  if (!status.ok() || wal_->wrote_frames) return status;
  // A COMMIT that writes no frame syncs nothing (sqlite3PagerCommitPhaseOne in
  // pager.c, SQLite 3.53.4), so the commits before it are not yet durable.
  ASSIGN_OR_RETURN(std::string mode, JournalMode(*this, /*only_ask=*/true));
  // Not for a database in memory, or one that the caller took out of WAL mode.
  if (mode != "wal") return absl::OkStatus();
  return MakeDurable();
}

absl::Status Connection::RunTransaction(
    absl::FunctionRef<absl::Status()> body) {
  int depth = savepoint_depth_;
  if (depth == 0) {
    if (ConnectionObserver *observer = state_->observer) {
      observer->SqliteTransaction(sync_transaction_);
    }
    RETURN_IF_ERROR(Exec("BEGIN IMMEDIATE"));
    state_->ended_in_body = false;
  } else {
    RETURN_IF_ERROR(Exec(absl::StrCat("SAVEPOINT sp_", depth)));
  }
  ++savepoint_depth_;

  absl::Status body_status = body();

  if (savepoint_depth_ != depth + 1) {
    // Invariant violation: body() should only ever change savepoint_depth_
    // via its own correctly-nested Transaction() calls, which always
    // restore it themselves before returning. Restore our own bookkeeping
    // to a known state and unwind rather than risk leaking an open
    // transaction/savepoint because of it.
    absl::Status invariant_status =
        InternalErrorBuilder()
        << "Connection::Transaction: savepoint depth changed unexpectedly "
           "while running body (expected "
        << (depth + 1) << ", got " << savepoint_depth_ << ")";
    savepoint_depth_ = depth;
    return UnwindFailedTransaction(depth, std::move(invariant_status));
  }
  --savepoint_depth_;

  // The body may have passed over a failure whose changes are still there.
  body_status.Update(undo_failed_);
  // Or it began another transaction after this one.
  if (body_status.ok() && state_->ended_in_body) {
    body_status = InternalErrorBuilder()
                  << "Connection::Transaction: the body ended the transaction, "
                     "or passed over a failure that did";
  }
  if (!body_status.ok()) {
    return UnwindFailedTransaction(depth, std::move(body_status));
  }
  wal_->kept_locks.commits = depth == 0;
  absl::Status commit_status =
      Exec(depth == 0 ? std::string("COMMIT")
                      : absl::StrCat("RELEASE SAVEPOINT sp_", depth));
  wal_->kept_locks.commits = false;
  if (commit_status.ok()) return absl::OkStatus();
  // A COMMIT's failure of the database's storage may be its fsync of the WAL
  // (a kSync one's, or the header's of a restarted WAL: walFrames in wal.c,
  // SQLite 3.53.4), whose error Linux reports to that fsync only: every
  // later MakeDurable returns it.
  if (IsStorageFailure(commit_status)) wal_->failure = commit_status;
  // A failing COMMIT/RELEASE (e.g. SQLITE_BUSY racing a reader) leaves the
  // transaction/savepoint open; unwind it so this connection doesn't stay
  // stuck "in a transaction" for every later Transaction() call.
  return UnwindFailedTransaction(depth, std::move(commit_status));
}

absl::Status Connection::ReadTransaction(
    absl::FunctionRef<absl::Status()> body) {
  if (savepoint_depth_ > 0) {
    return FailedPreconditionErrorBuilder()
           << "Connection::ReadTransaction: inside another transaction";
  }
  RETURN_IF_ERROR(Exec("BEGIN"));
  absl::Status status = RunInRead(body);
  status.Update(EndRead());
  return status;
}

absl::Status Connection::BeginRead() {
  RETURN_IF_ERROR(Exec("BEGIN"));
  // BEGIN reads nothing, and the first statement that does takes the state.
  return Exec("PRAGMA schema_version");
}

absl::Status Connection::RunInRead(absl::FunctionRef<absl::Status()> body) {
  state_->ended_in_body = false;
  ++savepoint_depth_;
  absl::Status status = body();
  --savepoint_depth_;
  if (!InTransaction() || state_->ended_in_body) {
    status.Update(InternalErrorBuilder()
                  << "Connection::ReadTransaction: the body ended the "
                     "transaction, or passed over a failure that did");
  } else if (sqlite3_txn_state(db_, /*zSchema=*/nullptr) == SQLITE_TXN_WRITE) {
    status.Update(FailedPreconditionErrorBuilder()
                  << "Connection::ReadTransaction: the body wrote");
  }
  return status;
}

absl::Status Connection::EndRead() {
  // One in the middle of its rows would keep the state that it reads, and with
  // it the log that a checkpoint could empty.
  ResetStatements();
  undo_failed_ = RollBack(/*depth=*/0);
  return undo_failed_;
}

absl::Status Connection::RollBack(int depth) {
  // SQLite may have rolled the whole transaction back itself (Prepared).
  if (!InTransaction()) return absl::OkStatus();
  if (depth == 0) return Run("ROLLBACK");
  RETURN_IF_ERROR(Run(absl::StrCat("ROLLBACK TO SAVEPOINT sp_", depth)));
  // ROLLBACK TO leaves the savepoint on the stack (so further statements
  // can retry within it); we always treat a failed Transaction() as fully
  // unwound, so also release it.
  return Run(absl::StrCat("RELEASE SAVEPOINT sp_", depth));
}

absl::Status Connection::Undo(int depth) {
  undo_failed_ = RollBack(depth);
  // A kSync one's level, which would make each later commit an fsync.
  if (depth == 0) undo_failed_.Update(Run("PRAGMA synchronous=NORMAL"));
  return undo_failed_;
}

absl::Status Connection::UnwindFailedTransaction(int depth,
                                                 absl::Status status) {
  if (absl::Status undone = Undo(depth); !undone.ok()) {
    LOG(WARNING) << "rolling back a failed transaction failed, no statement "
                    "runs until it has succeeded: "
                 << undone;
  }
  return status;
}

int64_t Connection::LastInsertRowId() const {
  return sqlite3_last_insert_rowid(db_);
}

int64_t Connection::Changes() const { return sqlite3_changes64(db_); }
int64_t Connection::TotalChanges() const {
  return sqlite3_total_changes64(db_);
}

void Connection::set_observer(ConnectionObserver *absl_nullable observer) {
  state_->observer = observer;
}

bool Connection::InTransaction() const {
  return sqlite3_get_autocommit(db_) == 0;
}

// --- ConnectionFactory ----------------------------------------------------

namespace {

absl::Status ApplyOpenPragmas(Connection &conn,
                              const ConnectionFactory &factory) {
  // Before the database is first read, or SQLite has made the -shm file.
  if (factory.only_user || factory.only_look) {
    RETURN_IF_ERROR(conn.Exec("PRAGMA locking_mode=EXCLUSIVE"));
  }
  bool changes_nothing = factory.only_look || factory.only_reads;
  if (changes_nothing) {
    RETURN_IF_ERROR(conn.Exec("PRAGMA query_only=ON"));
  }
  // SQLite answers journal_mode=WAL with the journal mode it ended up in,
  // not an error, when it cannot switch: "memory" for an in-memory or
  // temporary database (fine: nothing about it needs to be durable), and
  // the old mode (e.g. "delete") for a file whose VFS cannot provide WAL's
  // shared memory. A file-backed database must not run like that:
  // Durability and MakeDurable assume WAL.
  ASSIGN_OR_RETURN(std::string journal_mode,
                   JournalMode(conn, changes_nothing));
  // sqlite3_db_filename is "" for an in-memory or temporary database.
  std::string_view filename =
      absl::NullSafeStringView(sqlite3_db_filename(conn.Get(), "main"));
  if (!filename.empty() && journal_mode != "wal") {
    return FailedPreconditionErrorBuilder()
           << "Cannot put " << filename
           << " in WAL mode (PRAGMA journal_mode=WAL left it in "
              "journal_mode="
           << journal_mode
           << "); keep the database on a local filesystem that supports "
              "shared memory";
  }

  RETURN_IF_ERROR(conn.Exec("PRAGMA synchronous=NORMAL"));
  RETURN_IF_ERROR(conn.Exec("PRAGMA foreign_keys=ON"));
  // No busy_timeout (SQLite's default is none): a lock that is
  // not free gets an immediate, clear error, not a retry that waits out a
  // timer. No busy handler is set anywhere else.
  RETURN_IF_ERROR(conn.Exec("PRAGMA temp_store=MEMORY"));
  return absl::OkStatus();
}

// SQLite's autocheckpoint with its result kept: SQLite's own
// hook (sqlite3WalDefaultHook in main.c, SQLite 3.53.4) runs this PASSIVE
// checkpoint at its threshold and drops the result. The checkpoint fsyncs the
// WAL, then the database file (walCheckpoint in wal.c), and an error Linux
// reported there is gone from the next fsync (see MakeDurable). Only a
// failure of the database's storage is kept: SQLITE_LOCKED (a statement still
// reads: sqlite3BtreeCheckpoint in btree.c) or SQLITE_BUSY (another
// connection checkpoints) fsynced nothing. Returns SQLITE_OK: an error would
// fail the statement whose commit already stands
// (https://sqlite.org/c3ref/wal_hook.html).
int CheckpointAfterCommit(void *absl_nonnull arg, ::sqlite3 *absl_nonnull db,
                          const char *absl_nonnull db_name, int frames) {
  WalState &state = *static_cast<WalState *>(arg);
  // SQLite calls this only for a commit that wrote frames (doWalCallbacks in
  // vdbeapi.c, SQLite 3.53.4), once for each database that has them.
  if (std::string_view(db_name) == "main") {
    state.wrote_frames = true;
    state.committed_since_durable = true;
  }
  if (frames < state.autocheckpoint_frames) return SQLITE_OK;
  // Its fsync of the WAL would return 0 whether or not the disk has the frames
  // (MakeDurable), and it would copy them. Recovery then lays the older frames
  // before the gap over the newer database.
  if (!state.failure.ok()) return SQLITE_OK;
  if (state.is_left) {
    state.is_due = true;
    return SQLITE_OK;
  }
  // With SQLITE_OPEN_EXRESCODE the code is the extended one.
  int rc = sqlite3_wal_checkpoint_v2(db, db_name, SQLITE_CHECKPOINT_PASSIVE,
                                     /*pnLog=*/nullptr, /*pnCkpt=*/nullptr);
  if (StorageFailed(rc)) {
    state.failure =
        absl::StatusBuilder(MakeSqliteStatus(rc, sqlite3_errmsg(db)))
        << "SQLite's checkpoint of the database after a commit";
  }
  return SQLITE_OK;
}

// The frames from which SQLite's own hook checkpoints: what PRAGMA
// wal_autocheckpoint reports while that hook is installed (pragma.c,
// SQLite 3.53.4), SQLITE_DEFAULT_WAL_AUTOCHECKPOINT unless set.
absl::StatusOr<int> AutocheckpointFrames(Connection &conn) {
  ASSIGN_OR_RETURN(Statement pragma,
                   Statement::Prepare(conn, "PRAGMA wal_autocheckpoint"));
  ASSIGN_OR_RETURN(bool has_row, pragma.Step());
  RET_CHECK(has_row) << "PRAGMA wal_autocheckpoint returned no row";
  return pragma.Column<int>(0);
}

// Takes the locks that `kept` is about until `conn` closes its file, which uses
// `kept` till then.
absl::Status KeepLocks(Connection &conn, KeptLocks &kept) {
  // The locks are in the -shm file, which the first read opens.
  RETURN_IF_ERROR(conn.Exec("PRAGMA schema_version"));
  sqlite3_file *file = nullptr;
  int rc = sqlite3_file_control(conn.Get(), "main", SQLITE_FCNTL_FILE_POINTER,
                                static_cast<void *>(&file));
  RET_CHECK_EQ(rc, SQLITE_OK) << "every connection has a main database";
  // A database in memory has no file, and nobody else can open it.
  if (file->pMethods == nullptr) return absl::OkStatus();
  rc = file->pMethods->xShmLock(file, 0, kKeptLocks,
                                SQLITE_SHM_LOCK | SQLITE_SHM_EXCLUSIVE);
  if (rc != SQLITE_OK) return Sqlite3ErrorCodeToStatus(rc);
  kept = KeptLocks{*file->pMethods, file->pMethods};
  kept.xShmLock = LockButKept;
  kept.xShmUnmap = UnmapAndGiveBack;
  file->pMethods = &kept;
  return absl::OkStatus();
}

}  // namespace

absl::StatusOr<Connection> ConnectionFactory::Open() const {
  if (only_user && only_writer) {
    return FailedPreconditionErrorBuilder()
           << path
           << ": only_user and only_writer are both set, but the only user has "
              "no -shm file for the writer's locks";
  }
  ::sqlite3 *db = nullptr;
  int rc = sqlite3_open_v2(path.c_str(), &db,
                           flags | SQLITE_OPEN_NOMUTEX | SQLITE_OPEN_EXRESCODE,
                           vfs_name.empty() ? nullptr : vfs_name.c_str());
  if (db == nullptr) {
    // sqlite3_open_v2 failed before it could even allocate a handle (e.g.
    // OOM) -- there's no db handle left to pull a detailed errmsg from.
    RET_CHECK_NE(rc, SQLITE_OK);
    return Sqlite3ErrorCodeToStatus(rc);
  }
  // Wrap the handle immediately, even on failure, so ~Connection closes it --
  // sqlite3_open_v2 can allocate a (broken) db object even when it reports
  // an error.
  Connection conn(*db);
  if (rc != SQLITE_OK) return conn.LastErrorStatus();

  // Before anything reads the log, or the close of a connection whose reading
  // it failed would still copy it into the database. For a look,
  // LeaveWalAsFound has the last word below.
  if (only_look || only_reads) {
    RET_CHECK_EQ(sqlite3_db_config(db, SQLITE_DBCONFIG_NO_CKPT_ON_CLOSE, 1,
                                   static_cast<int *>(nullptr)),
                 SQLITE_OK);
  }
  // Else each run of a statement with `LIMIT ?` parses and plans it anew, for
  // the value bound to it (sqlite3_bind_*; expr.c, sqlite3ExprIsInteger, SQLite
  // 3.53.4). A plan here is by the schema alone.
  RET_CHECK_EQ(sqlite3_db_config(db, SQLITE_DBCONFIG_ENABLE_QPSG, 1,
                                 static_cast<int *>(nullptr)),
               SQLITE_OK);
  RETURN_IF_ERROR(ApplyOpenPragmas(conn, *this));
  if (only_look) RETURN_IF_ERROR(conn.LeaveWalAsFound());
  ASSIGN_OR_RETURN(int frames, AutocheckpointFrames(conn));
  conn.wal_ = std::make_unique<WalState>(
      WalState{.autocheckpoint_frames = frames, .only_reads = only_reads});
  // Replaces SQLite's own hook (sqlite3_wal_autocheckpoint installs it with
  // sqlite3_wal_hook; each replaces the other: main.c, SQLite 3.53.4).
  sqlite3_wal_hook(db, &CheckpointAfterCommit, conn.wal_.get());
  sqlite3_commit_hook(db, &Connection::RefuseCommitOfBody, conn.state_.get());
  sqlite3_rollback_hook(db, &Connection::NoteEndInBody, conn.state_.get());
  if (only_writer) {
    RETURN_IF_ERROR(KeepLocks(conn, conn.wal_->kept_locks));
  }
  ASSIGN_OR_RETURN(conn.durable_version_, conn.DataVersion());
  return conn;
}

}  // namespace bedrock::sqlite3
