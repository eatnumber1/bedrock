// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/sqlite_database.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/base/optimization.h"
#include "absl/base/thread_annotations.h"
#include "absl/cleanup/cleanup.h"
#include "absl/functional/any_invocable.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/string_view.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/not_held.h"
#include "bedrock/sqlite.h"
#include "bedrock/sqlite_state_number.h"
#include "bedrock/status.h"
#include "bedrock/syscalls_process.h"
#include "sqlite3.h"

namespace bedrock::sqlite3 {
namespace {

// Whether this thread runs a body of a Read() or a Write(), of any Database. It
// is of the thread and of no Database, as no Database alone can see these two
// hang: one thread reads A and there writes B while another reads B and there
// writes A, where each Write() waits for the other's read; and two threads that
// each write one of the two and there the other. Only InBody sets it.
thread_local bool g_in_body = false;

// Lives while a body runs. Bodies are not in each other (RefuseInBody).
class InBody {
 public:
  InBody() { g_in_body = true; }
  InBody(const InBody &) = delete;
  InBody &operator=(const InBody &) = delete;
  InBody(InBody &&) = delete;
  InBody &operator=(InBody &&) = delete;
  ~InBody() { g_in_body = false; }
};

absl::Status RefuseInBody() {
  if (ABSL_PREDICT_TRUE(!g_in_body)) return absl::OkStatus();
  return FailedPreconditionErrorBuilder()
         << "the body of a Read() or Write() may not read, write, sync or "
            "close a Database: it has a Snapshot or a Transaction for that";
}

using OnOpen = absl::AnyInvocable<absl::Status(Connection &) const>;

// A connection that reads. In cache lines of its own, so that threads that read
// write nothing that another reads.
struct ABSL_CACHELINE_ALIGNED Reader {
  absl::Mutex mutex;
  // Whether a body has the connection.
  bool is_taken ABSL_GUARDED_BY(mutex) = false;
  // Whether who gives it back ends its transaction, as EndRead() waits for it.
  bool must_end ABSL_GUARDED_BY(mutex) = false;
  // The next two are for who has taken the reader, or who holds the mutex while
  // nobody has. The first body opens the connection. Its transaction stays open
  // for the next body, which goes on with it if its state is still the newest.
  Connection connection;
  // Of the open transaction's state (StateNumber::OfSnapshot), or kNone if it
  // has none.
  uint64_t number = StateNumber::kNone;
};

// Whether the caller got the reader. It gives it back.
bool Take(Reader &reader) ABSL_EXCLUSIVE_LOCKS_REQUIRED(!reader.mutex) {
  absl::MutexLock lock(reader.mutex);
  return !std::exchange(reader.is_taken, true);
}

}  // namespace

absl::StatusOr<Statement *absl_nonnull> Snapshot::Prepared(
    std::string_view sql) const {
  return connection_.Prepared(sql);
}

uint64_t Snapshot::Number() const {
  return number_.has_value() ? *number_ : numbers_.Alone();
}

absl::Status Transaction::Exec(std::string_view sql) {
  return connection_.Exec(sql);
}

absl::Status Transaction::ExecScript(std::string_view sql) {
  return connection_.ExecScript(sql);
}

int64_t Transaction::LastInsertRowId() const {
  return connection_.LastInsertRowId();
}

int64_t Transaction::Changes() const { return connection_.Changes(); }

bool Transaction::IsOpen() const { return connection_.InTransaction(); }

absl::Status Transaction::Nested(absl::FunctionRef<absl::Status()> body) {
  return connection_.Transaction(body);
}

struct Database::State {
 public:
  State(ConnectionFactory readers, OnOpen on_open, Connection writes,
        size_t cpus)
      : factory_(std::move(readers)),
        on_open_(std::move(on_open)),
        writer_(std::move(writes)),
        of_cpu_(cpus) {
    writer_.LeaveLogToDatabase(number_);
  }

  State(const State &) = delete;
  State &operator=(const State &) = delete;
  State(State &&) = delete;
  State &operator=(State &&) = delete;
  // By no Database::Close(), which a body may not call: it may end a Database
  // of its own.
  ~State() {
    if (is_open_) LogIfFailed(Close(), "a database that was left open");
  }

  absl::Status Read(absl::FunctionRef<absl::Status(const Snapshot &)> body)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!more_mutex_);
  absl::Status Write(absl::FunctionRef<absl::Status(Transaction &)> body,
                     Durability durability)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!write_mutex_, !more_mutex_);
  absl::Status MakeDurable() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!write_mutex_);
  absl::StatusOr<bool> CommittedSinceDurable()
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!write_mutex_);
  absl::Status StorageFailure() const;
  absl::Status Close()
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!write_mutex_, !more_mutex_);
  bool is_open() const { return is_open_; }

 private:
  // A thread that reads takes the reader of its CPU, which is taken only if its
  // thread lost the CPU inside a body.
  Reader &TakeOne() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!more_mutex_);
  // Ends the transaction. If it stays open, for want of memory, the next to ask
  // tries again.
  static void EndTransaction(Reader &reader);
  static void GiveBack(Reader &reader)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!reader.mutex);
  // Returns once the transaction that the reader has open, if any, has ended,
  // after the body that is in it. Others may have begun since.
  static void EndRead(Reader &reader)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!reader.mutex);
  absl::StatusOr<Connection> OpenReader() const;
  // Has the reader, which the caller has taken, in a transaction whose state is
  // the newest.
  absl::Status BeginIfOld(Reader &reader);
  // Returns once each transaction that had begun before the call has ended.
  void EndReads() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!more_mutex_);
  absl::Status WriteAlone(absl::FunctionRef<absl::Status(Transaction &)> body,
                          Durability durability)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(write_mutex_, !more_mutex_);
  absl::Status CopyLog()
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(write_mutex_, !more_mutex_);
  // Has StorageFailure() say what the writer holds.
  void TellFailure() ABSL_EXCLUSIVE_LOCKS_REQUIRED(write_mutex_);

  const ConnectionFactory factory_;  // of a reader
  const OnOpen on_open_;
  bool is_open_ = true;  // changed by Close() alone
  // Held while a Write() runs.
  absl::Mutex write_mutex_;
  Connection writer_ ABSL_GUARDED_BY(write_mutex_);
  // The first failure. Written once, before `has_failed_` is set.
  absl::Status failure_;
  std::atomic<bool> has_failed_ = false;
  // Of the newest state. Only who writes changes it.
  StateNumber number_;

  std::vector<Reader> of_cpu_;
  absl::Mutex more_mutex_;
  // A list, as a reader stays where it is.
  std::list<Reader> more_ ABSL_GUARDED_BY(more_mutex_);
};

absl::Status Database::State::Read(
    absl::FunctionRef<absl::Status(const Snapshot &)> body) {
  Reader &reader = TakeOne();
  absl::Cleanup give_back = [&reader] { GiveBack(reader); };
  RETURN_IF_ERROR(BeginIfOld(reader));
  Snapshot snapshot(reader.connection, number_, reader.number);
  InBody in_body;
  return reader.connection.RunInRead([&] { return body(snapshot); });
}

absl::StatusOr<Connection> Database::State::OpenReader() const {
  ASSIGN_OR_RETURN(Connection connection, factory_.Open());
  InBody in_body;
  RETURN_IF_ERROR(on_open_(connection));
  return connection;
}

absl::Status Database::State::BeginIfOld(Reader &reader) {
  Connection &connection = reader.connection;
  if (connection.Get() == nullptr) {
    ASSIGN_OR_RETURN(connection, OpenReader());
  }
  // SQLite ends it by itself after some failures.
  if (ABSL_PREDICT_TRUE(connection.InTransaction() &&
                        number_.IsNewest(reader.number))) {
    return absl::OkStatus();
  }
  EndTransaction(reader);
  // One that fails to begin may be open all the same, and would take its state
  // in the middle of a body.
  reader.number = StateNumber::kNone;
  uint64_t now = number_.Now();
  RETURN_IF_ERROR(connection.BeginRead());
  reader.number = number_.OfSnapshot(now);
  return absl::OkStatus();
}

Reader &Database::State::TakeOne() {
  auto cpu = static_cast<size_t>(std::max(syscalls::sched_getcpu(), 0));
  for (size_t i = 0; i < of_cpu_.size(); ++i) {
    Reader &reader = of_cpu_[(cpu + i) % of_cpu_.size()];
    if (Take(reader)) return reader;
  }
  absl::MutexLock lock(more_mutex_);
  for (Reader &reader : more_) {
    if (Take(reader)) return reader;
  }
  Reader &reader = more_.emplace_back();
  Take(reader);
  return reader;
}

void Database::State::EndTransaction(Reader &reader) {
  if (reader.connection.Get() == nullptr ||
      !reader.connection.InTransaction()) {
    return;
  }
  LogIfFailed(reader.connection.EndRead(), "the end of a read of a database");
}

void Database::State::GiveBack(Reader &reader) {
  absl::MutexLock lock(reader.mutex);
  if (std::exchange(reader.must_end, false)) EndTransaction(reader);
  reader.is_taken = false;
}

void Database::State::EndRead(Reader &reader) {
  absl::MutexLock lock(reader.mutex);
  if (!reader.is_taken) {
    EndTransaction(reader);
    return;
  }
  reader.must_end = true;
  auto has_ended = [&reader]() ABSL_SHARED_LOCKS_REQUIRED(reader.mutex) {
    return !reader.must_end;
  };
  reader.mutex.Await(absl::Condition(&has_ended));
}

void Database::State::EndReads() {
  for (Reader &reader : of_cpu_) EndRead(reader);
  // Not with the mutex, which a read may want that is not waited for.
  std::vector<Reader *> others;
  {
    absl::MutexLock lock(more_mutex_);
    others.reserve(more_.size());
    for (Reader &reader : more_) others.push_back(&reader);
  }
  for (Reader *reader : others) EndRead(*reader);
}

absl::Status Database::State::CopyLog() {
  // Who begins to read shares the mark of an older commit if none is at the
  // last one and it gets none to move there (walTryBeginRead in wal.c, SQLite
  // 3.53.4), and would hold the copy back. After this, only the highest of the
  // older marks is still shared.
  EndReads();
  // So the writer puts one at the last commit, unless another thread is about
  // to, and after the next call one is there. Who begins then takes that.
  RETURN_IF_ERROR(writer_.Exec("PRAGMA schema_version"));
  EndReads();
  // Who began during that call may have missed it. formal/database_log.tla has
  // this order, and what goes wrong without each step.
  EndReads();
  RETURN_IF_ERROR(writer_.CopyLog());
  // Who reads the log and not yet the database alone would keep the next commit
  // from beginning a new one (walRestartLog).
  EndReads();
  return absl::OkStatus();
}

absl::Status Database::State::Write(
    absl::FunctionRef<absl::Status(Transaction &)> body,
    Durability durability) {
  absl::MutexLock lock(write_mutex_);
  absl::Status status = WriteAlone(body, durability);
  TellFailure();
  return status;
}

absl::Status Database::State::WriteAlone(
    absl::FunctionRef<absl::Status(Transaction &)> body,
    Durability durability) {
  RETURN_IF_ERROR(StorageFailure());
  // The last Write() could not copy it.
  if (writer_.LogIsDue()) RETURN_IF_ERROR(CopyLog());
  absl::Status status = absl::OkStatus();
  {
    Transaction transaction(writer_, number_, /*number=*/std::nullopt);
    InBody in_body;
    auto run = [&] {
      absl::Status done = body(transaction);
      // One left open would refuse the COMMIT if it writes, and else keep its
      // table from the next Write(), and one that failed would give its failure
      // again. Not where a Nested() ends: the body around it may be in the
      // middle of rows of its own.
      transaction.connection_.ResetPrepared();
      return done;
    };
    status = writer_.Transaction(run, durability);
  }
  number_.AfterShown();
  RETURN_IF_ERROR(status);
  if (!writer_.LogIsDue()) return absl::OkStatus();
  // What is committed stays so if this fails.
  LogIfFailed(CopyLog(),
              "a copy of a database's log, without which the next Write() "
              "writes nothing");
  return absl::OkStatus();
}

absl::Status Database::State::MakeDurable() {
  absl::MutexLock lock(write_mutex_);
  absl::Status status = writer_.MakeDurable();
  TellFailure();
  return status;
}

absl::StatusOr<bool> Database::State::CommittedSinceDurable() {
  absl::MutexLock lock(write_mutex_);
  return writer_.CommittedSinceDurable();
}

void Database::State::TellFailure() {
  if (has_failed_.load(std::memory_order_relaxed)) return;
  failure_ = writer_.StorageFailure();
  has_failed_.store(!failure_.ok(), std::memory_order_release);
}

absl::Status Database::State::StorageFailure() const {
  return has_failed_.load(std::memory_order_acquire) ? failure_
                                                     : absl::OkStatus();
}

absl::Status Database::State::Close() {
  is_open_ = false;
  absl::Status status = absl::OkStatus();
  for (Reader &reader : of_cpu_) status.Update(reader.connection.Close());
  {
    absl::MutexLock lock(more_mutex_);
    for (Reader &reader : more_) status.Update(reader.connection.Close());
  }
  absl::MutexLock lock(write_mutex_);
  // SQLite copies the log itself as the last connection closes, but is OK even
  // if that fails (sqlite3PagerClose in pager.c, SQLite 3.53.4), and the
  // kernel tells of a failed fsync once. Nothing is left for it to copy now.
  bool is_closed = writer_.Get() == nullptr;
  if (!is_closed && StorageFailure().ok()) {
    if (absl::Status copied = writer_.CopyLog(); !copied.ok()) {
      status.Update(copied);
      status.Update(writer_.LeaveWalAsFound());
    }
    TellFailure();
  }
  status.Update(writer_.Close());
  return status;
}

absl::StatusOr<Database> Database::Open(ConnectionFactory factory) {
  return Open(std::move(factory),
              [](Connection &) { return absl::OkStatus(); });
}

absl::StatusOr<Database> Database::Open(
    ConnectionFactory factory,
    absl::FunctionRef<absl::Status(Connection &)> prepare) {
  return Open(std::move(factory), prepare,
              [](Connection &) { return absl::OkStatus(); });
}

absl::StatusOr<Database> Database::Open(
    ConnectionFactory factory,
    absl::FunctionRef<absl::Status(Connection &)> prepare, OnOpen on_open) {
  if (factory.only_user || factory.only_look || factory.only_reads ||
      factory.only_writer) {
    return InvalidArgumentErrorBuilder()
           << factory.path
           << ": a Database chooses the kind of its connections";
  }
  if (!factory.vfs_name.empty()) {
    return InvalidArgumentErrorBuilder()
           << factory.path << ": not with the VFS " << factory.vfs_name;
  }
  // SQLite's own, whose first connection locks the database's file for the
  // whole program (unixFileLock in os_unix.c, SQLite 3.53.4): another program
  // could hold the log back. The log's index is then in this program's memory
  // and in no -shm file, a mapping of which is a SIGBUS once its disk is full.
  factory.vfs_name = "unix-excl";
  ConnectionFactory writes = factory;
  writes.only_writer = true;
  factory.only_reads = true;
  // A reader makes no new database where the file is gone.
  factory.flags = factory.flags & ~SQLITE_OPEN_CREATE;
  ASSIGN_OR_RETURN(Connection writer, writes.Open());
  if (absl::NullSafeStringView(sqlite3_db_filename(writer.Get(), "main"))
          .empty()) {
    return FailedPreconditionErrorBuilder()
           << factory.path
           << ": each connection to a database without a file has its own";
  }
  // SQLite does not lock what it may only read.
  if (sqlite3_db_readonly(writer.Get(), "main") != 0) {
    return FailedPreconditionErrorBuilder()
           << factory.path << ": this program may not write to it";
  }
  RETURN_IF_ERROR(on_open(writer));
  RETURN_IF_ERROR(prepare(writer));
  RETURN_IF_ERROR(writer.StorageFailure());
  return Database(std::make_unique<State>(
      std::move(factory), std::move(on_open), std::move(writer),
      std::max(std::thread::hardware_concurrency(), 1U)));
}

Database::Database(absl_nonnull std::unique_ptr<State> state)
    : state_(std::move(state)) {}

Database::Database(Database &&) noexcept = default;
Database &Database::operator=(Database &&) noexcept = default;
Database::~Database() = default;

absl::Status Database::EnsureMayCall() const {
  RETURN_IF_ERROR(RefuseInBody());
  if (state_ == nullptr || !state_->is_open()) {
    return FailedPreconditionErrorBuilder() << "the database is closed";
  }
  return absl::OkStatus();
}

absl::Status Database::RunRead(
    absl::FunctionRef<absl::Status(const Snapshot &)> body) {
  RETURN_IF_ERROR(EnsureMayCall());
  return state_->Read(body);
}

absl::Status Database::RunWrite(
    absl::FunctionRef<absl::Status(Transaction &)> body,
    Durability durability) {
  RETURN_IF_ERROR(EnsureMayCall());
  return state_->Write(body, durability);
}

absl::Status Database::MakeDurable() {
  RETURN_IF_ERROR(EnsureMayCall());
  return state_->MakeDurable();
}

absl::StatusOr<bool> Database::CommittedSinceDurable() const {
  RETURN_IF_ERROR(EnsureMayCall());
  return state_->CommittedSinceDurable();
}

absl::Status Database::StorageFailure() const {
  return state_ == nullptr ? absl::OkStatus() : state_->StorageFailure();
}

absl::Status Database::Close() {
  RETURN_IF_ERROR(RefuseInBody());
  return state_ == nullptr ? absl::OkStatus() : state_->Close();
}

}  // namespace bedrock::sqlite3
