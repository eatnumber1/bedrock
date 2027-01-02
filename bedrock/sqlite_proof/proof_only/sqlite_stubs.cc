// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Stand-ins for SQLite's C interface and Abseil helpers that crux-llvm cannot
// run directly, over the shipped bedrock/sqlite.cc.
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <source_location>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/strings/cord.h"
#include "absl/strings/str_cat.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/span_of.h"
#include "bedrock/sqlite.h"
#include "bedrock/sqlite_proof/fake_sqlite.h"
#include "sqlite3.h"

struct sqlite3 {
  int dummy;
};

struct sqlite3_stmt {
  int index;
};

namespace bedrock {
namespace {

// Distinct statement slot offsets in g_sqlite.stmts / g_cache.
constexpr int kSlotBegin = 0;  // BEGIN
constexpr int kSlotBeginImmediate = 1;  // BEGIN IMMEDIATE
constexpr int kSlotCommit = 2;  // COMMIT
constexpr int kSlotRollback = 3;  // ROLLBACK
constexpr int kSlotSavepointBase = 4;  // SAVEPOINT sp_0..2
constexpr int kSlotReleaseBase = 7;  // RELEASE SAVEPOINT sp_0..2
constexpr int kSlotRollbackToBase = 10;  // ROLLBACK TO SAVEPOINT sp_0..2
constexpr int kSlotPragmaSyncFull = 13;  // PRAGMA synchronous=FULL
constexpr int kSlotPragmaSyncNormal = 14;  // PRAGMA synchronous=NORMAL
constexpr int kSlotPragmaJournalMode = 15;  // journal_mode, set or asked
constexpr int kSlotPragmaAutocheckpoint = 16;  // PRAGMA wal_autocheckpoint
constexpr int kSlotPragmaOther = 17;  // other open-time PRAGMAs
constexpr int kSlotRead = 18;  // caller read R0
constexpr int kSlotWriteBase = 19;  // caller writes W0..W7
constexpr int kSlotFallback = 27;  // uncategorized SQL
constexpr int kMaxSpVariants = 3;  // sp_0, sp_1, sp_2
constexpr int kMaxWrites = 8;  // W0..W7
constexpr int kKeptWriteId = 6;  // W6: kept cached statement
constexpr int kDirectWriteId = 7;  // W7: kept direct statement
constexpr int kDecimalBase = 10;  // base 10 for FastInt
constexpr int kWalBytes = 3;  // length of "wal"
constexpr int kDefaultAutocheckpoint = 1000;  // SQLite default WAL threshold
constexpr size_t kPrefixSavepointLen = 13;  // strlen("SAVEPOINT sp_")
constexpr size_t kPrefixReleaseLen = 21;  // strlen("RELEASE SAVEPOINT sp_")
constexpr size_t kPrefixRollbackToLen = 25;  // strlen("ROLLBACK TO SAVEPOINT sp_")
constexpr size_t kPrefixShortRollbackToLen = 6;  // strlen("RB_SP_")

::sqlite3 g_db_handle = {.dummy = 1};
std::array<sqlite3_stmt, kMaxStmts> g_stmt_handles = {};

// The hook that sqlite3_wal_hook set, and its argument.
const void *absl_nullable g_wal_hook = nullptr;
void *absl_nullable g_wal_hook_arg = nullptr;

void ClearCache();

bool StartsWith(std::string_view s, std::string_view prefix) {
  if (s.size() < prefix.size()) return false;
  for (size_t i = 0; i < prefix.size(); ++i) {
    if (s[i] != prefix[i]) return false;
  }
  return true;
}

bool Equals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (a[i] != b[i]) return false;
  }
  return true;
}

StmtKind ClassifySavepoint(std::string_view sql, uint8_t &sp_num) {
  if (StartsWith(sql, "SAVEPOINT sp_")) {
    if (sql.size() > kPrefixSavepointLen) {
      sp_num = static_cast<uint8_t>(sql[kPrefixSavepointLen] - '0');
    }
    return StmtKind::kSavepoint;
  }
  if (StartsWith(sql, "RELEASE SAVEPOINT sp_")) {
    if (sql.size() > kPrefixReleaseLen) {
      sp_num = static_cast<uint8_t>(sql[kPrefixReleaseLen] - '0');
    }
    return StmtKind::kReleaseSavepoint;
  }
  if (StartsWith(sql, "ROLLBACK TO SAVEPOINT sp_")) {
    if (sql.size() > kPrefixRollbackToLen) {
      sp_num = static_cast<uint8_t>(sql[kPrefixRollbackToLen] - '0');
    }
    return StmtKind::kRollbackToSavepoint;
  }
  if (StartsWith(sql, "RB_SP_")) {
    if (sql.size() > kPrefixShortRollbackToLen) {
      sp_num = static_cast<uint8_t>(sql[kPrefixShortRollbackToLen] - '0');
    }
    return StmtKind::kRollbackToSavepoint;
  }
  return StmtKind::kNone;
}

StmtKind ClassifyPragma(std::string_view sql) {
  if (Equals(sql, "PRAGMA synchronous=FULL")) return StmtKind::kPragmaSyncFull;
  if (Equals(sql, "PRAGMA synchronous=NORMAL")) {
    return StmtKind::kPragmaSyncNormal;
  }
  if (Equals(sql, "PRAGMA journal_mode=WAL") ||
      Equals(sql, "SELECT journal_mode FROM pragma_journal_mode")) {
    return StmtKind::kPragmaJournalMode;
  }
  if (Equals(sql, "PRAGMA wal_autocheckpoint")) {
    return StmtKind::kPragmaAutocheckpoint;
  }
  if (StartsWith(sql, "PRAGMA ")) return StmtKind::kPragmaOther;
  return StmtKind::kNone;
}

StmtKind ClassifySql(std::string_view sql, uint8_t &write_id, uint8_t &sp_num) {
  write_id = 0;
  sp_num = 0;
  if (Equals(sql, "BEGIN")) return StmtKind::kBegin;
  if (Equals(sql, "BEGIN IMMEDIATE")) return StmtKind::kBeginImmediate;
  if (Equals(sql, "COMMIT")) return StmtKind::kCommit;
  if (Equals(sql, "ROLLBACK")) return StmtKind::kRollback;
  if (StmtKind sp = ClassifySavepoint(sql, sp_num); sp != StmtKind::kNone) {
    return sp;
  }
  if (StmtKind pr = ClassifyPragma(sql); pr != StmtKind::kNone) return pr;
  if (sql.size() == 2 && sql[0] == 'W' && sql[1] >= '0' && sql[1] <= '7') {
    write_id = static_cast<uint8_t>(sql[1] - '0');
    return StmtKind::kWrite;
  }
  return StmtKind::kRead;
}

int SqlSlot(StmtKind kind, uint8_t write_id, uint8_t sp_num) {
  int sp_off = sp_num < kMaxSpVariants ? sp_num : kMaxSpVariants - 1;
  int w_off = write_id < kMaxWrites ? write_id : kMaxWrites - 1;
  switch (kind) {
    case StmtKind::kBegin:
      return kSlotBegin;
    case StmtKind::kBeginImmediate:
      return kSlotBeginImmediate;
    case StmtKind::kCommit:
      return kSlotCommit;
    case StmtKind::kRollback:
      return kSlotRollback;
    case StmtKind::kSavepoint:
      return kSlotSavepointBase + sp_off;
    case StmtKind::kReleaseSavepoint:
      return kSlotReleaseBase + sp_off;
    case StmtKind::kRollbackToSavepoint:
      return kSlotRollbackToBase + sp_off;
    case StmtKind::kPragmaSyncFull:
      return kSlotPragmaSyncFull;
    case StmtKind::kPragmaSyncNormal:
      return kSlotPragmaSyncNormal;
    case StmtKind::kPragmaJournalMode:
      return kSlotPragmaJournalMode;
    case StmtKind::kPragmaAutocheckpoint:
      return kSlotPragmaAutocheckpoint;
    case StmtKind::kPragmaOther:
      return kSlotPragmaOther;
    case StmtKind::kRead:
      return kSlotRead;
    case StmtKind::kWrite:
      return kSlotWriteBase + w_off;
    case StmtKind::kNone:
      return kSlotFallback;
  }
}

void ResetTxState() {
  g_sqlite.in_tx = false;
  g_sqlite.is_write_tx = false;
  g_sqlite.tx_writes = 0;
  g_sqlite.sp_depth = 0;
}

int FailWith(int rc) {
  g_sqlite.last_rc = rc;
  return rc;
}

int DoneCode(bool is_exec) { return is_exec ? SQLITE_OK : SQLITE_DONE; }

void NoteSqlArrival(StmtKind kind) {
  bool is_caller = kind == StmtKind::kWrite || kind == StmtKind::kRead;
  bool starts_tx_in_body =
      kind == StmtKind::kSavepoint && g_sqlite.body_depth > 0;
  if (is_caller && g_sqlite.failed_tx_open) {
    g_sqlite.caller_sql_in_failed_tx = true;
  }
  if ((is_caller || starts_tx_in_body) && g_sqlite.body_depth > 0 &&
      !g_sqlite.in_tx) {
    g_sqlite.caller_sql_after_auto_rollback = true;
  }
}

int ExecBegin(bool immediate, bool is_exec) {
  if (g_sqlite.in_tx) return FailWith(SQLITE_ERROR);
  g_sqlite.in_tx = true;
  g_sqlite.is_write_tx = immediate;
  g_sqlite.tx_writes = 0;
  g_sqlite.sp_depth = 0;
  return DoneCode(is_exec);
}

int ExecSavepoint(bool is_exec) {
  if (!g_sqlite.in_tx) {
    g_sqlite.in_tx = true;
    g_sqlite.is_write_tx = false;
    g_sqlite.tx_writes = 0;
    g_sqlite.sp_depth = 0;
  }
  if (g_sqlite.sp_depth < kMaxSavepoints) {
    g_sqlite.sp_writes[static_cast<size_t>(g_sqlite.sp_depth)] =
        g_sqlite.tx_writes;
    ++g_sqlite.sp_depth;
  }
  return DoneCode(is_exec);
}

int ExecRollbackTo(bool is_exec) {
  ++g_sqlite.rollback_attempts;
  if (g_sqlite.force_rollback_fail ||
      (g_sqlite.allow_rollback_fail && Either("rollback_to fail"))) {
    return FailWith(SQLITE_NOMEM);
  }
  if (g_sqlite.sp_depth > 0) {
    g_sqlite.tx_writes =
        g_sqlite.sp_writes[static_cast<size_t>(g_sqlite.sp_depth - 1)];
  }
  return DoneCode(is_exec);
}

int FailSync() {
  g_sqlite.sync_failed = true;
  return FailWith(SQLITE_IOERR_FSYNC);
}

int SyncLog(sqlite3_file *absl_nonnull, int) {
  ++g_sqlite.log_syncs;
  if (g_sqlite.allow_log_sync_fail && Either("log sync fail")) {
    return FailSync();
  }
  g_sqlite.unsynced = false;
  return SQLITE_OK;
}

constexpr sqlite3_io_methods kLogMethods = [] {
  sqlite3_io_methods methods = {};
  methods.xSync = &SyncLog;
  return methods;
}();
sqlite3_file g_log = {.pMethods = &kLogMethods};

// A commit of changes: it writes frames, unless each write left every byte as
// it was, and calls the hook if it wrote any.
void CommitToLog() {
  if (g_sqlite.allow_unchanged_commit && Either("commit changes no byte")) {
    return;
  }
  g_sqlite.unsynced = !g_sqlite.sync_full;
  if (g_wal_hook == nullptr) return;
  int frames = g_sqlite.allow_long_log && Either("the log is long")
                   ? kDefaultAutocheckpoint
                   : 1;
  reinterpret_cast<int (*)(void *absl_nullable, ::sqlite3 *absl_nonnull,
                           const void *absl_nonnull, int)>(
      const_cast<void *>(g_wal_hook))(g_wal_hook_arg, &g_db_handle, "main",
                                      frames);
}

int ExecCommit(bool is_exec) {
  if (!g_sqlite.in_tx) return FailWith(SQLITE_ERROR);
  if (g_sqlite.allow_commit_fail && Either("commit fail")) {
    if (g_sqlite.allow_auto_rollback && Either("commit auto rollback")) {
      ResetTxState();
    }
    return FailWith(SQLITE_BUSY);
  }
  if (g_sqlite.allow_commit_sync_fail && g_sqlite.sync_full &&
      g_sqlite.tx_writes != 0 && Either("commit sync fail")) {
    return FailSync();
  }
  g_sqlite.committed_writes |= g_sqlite.tx_writes;
  bool wrote = g_sqlite.tx_writes != 0;
  ResetTxState();
  if (wrote) CommitToLog();
  ++g_sqlite.data_version;
  return DoneCode(is_exec);
}

int ExecRollback(bool is_exec) {
  ++g_sqlite.rollback_attempts;
  if (!g_sqlite.in_tx) return FailWith(SQLITE_ERROR);
  if (g_sqlite.force_rollback_fail ||
      (g_sqlite.allow_rollback_fail && Either("rollback fail"))) {
    return FailWith(SQLITE_NOMEM);
  }
  ResetTxState();
  g_sqlite.failed_tx_open = false;
  return DoneCode(is_exec);
}

int ExecPragmaSync(bool full, bool is_exec) {
  if (g_sqlite.in_tx) return FailWith(SQLITE_ERROR);
  if (g_sqlite.allow_pragma_fail && Either("pragma sync fail")) {
    return FailWith(SQLITE_NOMEM);
  }
  g_sqlite.sync_full = full;
  return DoneCode(is_exec);
}

int ExecWrite(uint8_t write_id, bool is_exec) {
  if (g_sqlite.in_tx && g_sqlite.force_auto_rollback) {
    g_sqlite.force_auto_rollback = false;
    ResetTxState();
    return FailWith(SQLITE_FULL);
  }
  if (g_sqlite.allow_step_fail && Either("write step fail")) {
    if (g_sqlite.in_tx && g_sqlite.allow_auto_rollback &&
        Either("write auto rollback")) {
      ResetTxState();
    }
    return FailWith(SQLITE_FULL);
  }
  if (g_sqlite.in_tx) {
    g_sqlite.tx_writes |= (uint32_t{1} << write_id);
    g_sqlite.is_write_tx = true;
  } else {
    g_sqlite.committed_writes |= (uint32_t{1} << write_id);
    ++g_sqlite.data_version;
    CommitToLog();
  }
  return DoneCode(is_exec);
}

int ExecRead(bool is_exec) {
  if (g_sqlite.allow_step_fail && Either("read step fail")) {
    if (g_sqlite.in_tx && g_sqlite.allow_auto_rollback &&
        Either("read auto rollback")) {
      ResetTxState();
    }
    return FailWith(SQLITE_IOERR);
  }
  return DoneCode(is_exec);
}

int ExecuteKind(StmtKind kind, uint8_t write_id, int &row_step, bool is_exec) {
  NoteSqlArrival(kind);
  switch (kind) {
    case StmtKind::kBegin:
      return ExecBegin(/*immediate=*/false, is_exec);
    case StmtKind::kBeginImmediate:
      return ExecBegin(/*immediate=*/true, is_exec);
    case StmtKind::kSavepoint:
      return ExecSavepoint(is_exec);
    case StmtKind::kReleaseSavepoint:
      if (g_sqlite.allow_commit_fail && Either("release fail")) {
        return FailWith(SQLITE_BUSY);
      }
      if (g_sqlite.sp_depth > 0) --g_sqlite.sp_depth;
      return DoneCode(is_exec);
    case StmtKind::kRollbackToSavepoint:
      return ExecRollbackTo(is_exec);
    case StmtKind::kCommit:
      return ExecCommit(is_exec);
    case StmtKind::kRollback:
      return ExecRollback(is_exec);
    case StmtKind::kPragmaSyncFull:
      return ExecPragmaSync(/*full=*/true, is_exec);
    case StmtKind::kPragmaSyncNormal:
      return ExecPragmaSync(/*full=*/false, is_exec);
    case StmtKind::kPragmaJournalMode:
    case StmtKind::kPragmaAutocheckpoint:
      if (!is_exec && row_step == 0) {
        row_step = 1;
        return SQLITE_ROW;
      }
      return DoneCode(is_exec);
    case StmtKind::kPragmaOther:
      return DoneCode(is_exec);
    case StmtKind::kWrite:
      return ExecWrite(write_id, is_exec);
    case StmtKind::kRead:
      return ExecRead(is_exec);
    case StmtKind::kNone:
      return FailWith(SQLITE_ERROR);
  }
}

}  // namespace

// NOLINTBEGIN(misc-use-internal-linkage): return type of the __asm__ cache
// stubs below.
using CacheEntry =
    std::pair<const std::string, std::unique_ptr<sqlite3::Statement>>;

struct FakeCacheIter {
  int8_t *absl_nullable ctrl;
  CacheEntry *absl_nullable slot;
};
// NOLINTEND(misc-use-internal-linkage)

namespace {

// Layout-compatible with CacheEntry (Cached only loads `it->second`), while
// trivially constructible/destructible so no global constructors or heap
// allocations occur on symbolic branches.
struct alignas(CacheEntry) FakePair {
  std::array<char, sizeof(std::string)> unused_key = {};
  sqlite3::Statement *absl_nullable stmt = nullptr;
};
static_assert(sizeof(FakePair) == sizeof(CacheEntry));

struct FakeCacheSlot {
  bool in_use = false;
  FakePair pair = {};
  CacheEntry *absl_nonnull ptr() {
    return reinterpret_cast<CacheEntry *>(&pair);
  }
};

int8_t g_full_ctrl = 0;
std::array<FakeCacheSlot, kMaxStmts> g_cache = {};

void ClearCache() {
  for (FakeCacheSlot &slot : g_cache) {
    if (slot.in_use) {
      delete slot.pair.stmt;
      slot.pair.stmt = nullptr;
      slot.in_use = false;
    }
  }
}

int CacheSlotFor(std::string_view key) {
  uint8_t write_id = 0;
  uint8_t sp_num = 0;
  StmtKind kind = ClassifySql(key, write_id, sp_num);
  return SqlSlot(kind, write_id, sp_num);
}

bool PrepareShouldFail(StmtKind kind) {
  bool rollback_kind =
      kind == StmtKind::kRollback || kind == StmtKind::kRollbackToSavepoint;
  if (rollback_kind && g_sqlite.force_rollback_fail) {
    ++g_sqlite.rollback_attempts;
    return true;
  }
  if (rollback_kind && g_sqlite.allow_rollback_fail) {
    if (Either("prepare rollback fail")) {
      ++g_sqlite.rollback_attempts;
      return true;
    }
    return false;
  }
  return g_sqlite.allow_prepare_fail && Either("prepare fail");
}

}  // namespace

// The linker resolves these names, as SQLite's and Abseil's symbols (the
// `__asm__` of each).
// NOLINTBEGIN(misc-use-internal-linkage,modernize-use-string-view)

int SqliteOpenV2(const void *absl_nullable,
                 ::sqlite3 *absl_nullable *absl_nonnull pp_db, int,
                 const void *absl_nullable) __asm__("sqlite3_open_v2");
int SqliteOpenV2(const void *absl_nullable,
                 ::sqlite3 *absl_nullable *absl_nonnull pp_db, int,
                 const void *absl_nullable) {
  ClearCache();
  g_sqlite.open = true;
  g_sqlite.last_rc = SQLITE_OK;
  *pp_db = &g_db_handle;
  return SQLITE_OK;
}

int SqliteClose(::sqlite3 *absl_nullable) __asm__("sqlite3_close");
int SqliteClose(::sqlite3 *absl_nullable) {
  ClearCache();
  g_sqlite.open = false;
  return SQLITE_OK;
}

int SqliteDbConfig(::sqlite3 *absl_nullable, int, int,
                   int *absl_nullable) __asm__("proof_sqlite3_db_config");
int SqliteDbConfig(::sqlite3 *absl_nullable, int, int, int *absl_nullable) {
  return SQLITE_OK;
}

int SqliteFileControl(::sqlite3 *absl_nullable, const void *absl_nullable,
                      int op,
                      void *absl_nullable arg) __asm__("sqlite3_file_control");
int SqliteFileControl(::sqlite3 *absl_nullable, const void *absl_nullable,
                      int op, void *absl_nullable arg) {
  if (op == SQLITE_FCNTL_DATA_VERSION && arg != nullptr) {
    *static_cast<unsigned int *>(arg) = g_sqlite.data_version;
  }
  if (op == SQLITE_FCNTL_JOURNAL_POINTER && arg != nullptr) {
    *static_cast<sqlite3_file **>(arg) = &g_log;
  }
  return SQLITE_OK;
}

const void *absl_nonnull SqliteDbFilename(::sqlite3 *absl_nullable,
                                          const void *absl_nullable)
    __asm__("sqlite3_db_filename");
const void *absl_nonnull SqliteDbFilename(::sqlite3 *absl_nullable,
                                          const void *absl_nullable) {
  return "db";
}

void *absl_nullable SqliteWalHook(::sqlite3 *absl_nullable,
                                  const void *absl_nullable hook,
                                  void *absl_nullable arg)
    __asm__("sqlite3_wal_hook");
void *absl_nullable SqliteWalHook(::sqlite3 *absl_nullable,
                                  const void *absl_nullable hook,
                                  void *absl_nullable arg) {
  g_wal_hook = hook;
  g_wal_hook_arg = arg;
  return nullptr;
}

// The proofs' bodies end no transaction by SQL.
void *absl_nullable SqliteCommitHook(
    ::sqlite3 *absl_nullable, const void *absl_nullable,
    void *absl_nullable) __asm__("sqlite3_commit_hook");
void *absl_nullable SqliteCommitHook(::sqlite3 *absl_nullable,
                                     const void *absl_nullable,
                                     void *absl_nullable) {
  return nullptr;
}

void *absl_nullable SqliteRollbackHook(
    ::sqlite3 *absl_nullable, const void *absl_nullable,
    void *absl_nullable) __asm__("sqlite3_rollback_hook");
void *absl_nullable SqliteRollbackHook(::sqlite3 *absl_nullable,
                                       const void *absl_nullable,
                                       void *absl_nullable) {
  return nullptr;
}

int SqlitePrepareV3(::sqlite3 *absl_nullable, const void *absl_nonnull z_sql,
                    int n_byte, unsigned int,
                    sqlite3_stmt *absl_nullable *absl_nonnull pp_stmt,
                    const void *absl_nullable *absl_nullable pz_tail)
    __asm__("sqlite3_prepare_v3");
int SqlitePrepareV3(::sqlite3 *absl_nullable, const void *absl_nonnull z_sql,
                    int n_byte, unsigned int,
                    sqlite3_stmt *absl_nullable *absl_nonnull pp_stmt,
                    const void *absl_nullable *absl_nullable pz_tail) {
  size_t len = n_byte >= 0 ? static_cast<size_t>(n_byte) : 0;
  std::string_view sql(static_cast<const char *>(z_sql), len);
  uint8_t write_id = 0;
  uint8_t sp_num = 0;
  StmtKind kind = ClassifySql(sql, write_id, sp_num);

  NoteSqlArrival(kind);
  if (PrepareShouldFail(kind)) {
    *pp_stmt = nullptr;
    return FailWith(SQLITE_NOMEM);
  }

  int slot = SqlSlot(kind, write_id, sp_num);
  FakeStmt &s = g_sqlite.stmts[static_cast<size_t>(slot)];
  s = {};
  s.in_use = true;
  s.kind = kind;
  s.write_id = write_id;
  s.sp_num = sp_num;
  size_t copy = len < s.sql.size() - 1 ? len : s.sql.size() - 1;
#pragma clang loop vectorize(disable) interleave(disable)
  for (size_t k = 0; k < copy; ++k) s.sql[k] = sql[k];
  s.sql[copy] = '\0';
  g_stmt_handles[static_cast<size_t>(slot)].index = slot;
  *pp_stmt = &g_stmt_handles[static_cast<size_t>(slot)];
  if (pz_tail != nullptr) *pz_tail = std::to_address(sql.end());
  return SQLITE_OK;
}

int SqliteStep(sqlite3_stmt *absl_nonnull p_stmt) __asm__("sqlite3_step");
int SqliteStep(sqlite3_stmt *absl_nonnull p_stmt) {
  FakeStmt &s = g_sqlite.stmts[static_cast<size_t>(p_stmt->index)];
  s.active = true;
  int rc = ExecuteKind(s.kind, s.write_id, s.row_step, /*is_exec=*/false);
  if (rc != SQLITE_ROW) s.active = false;
  return rc;
}

int SqliteReset(sqlite3_stmt *absl_nonnull p_stmt) __asm__("sqlite3_reset");
int SqliteReset(sqlite3_stmt *absl_nonnull p_stmt) {
  FakeStmt &s = g_sqlite.stmts[static_cast<size_t>(p_stmt->index)];
  s.active = false;
  s.row_step = 0;
  return SQLITE_OK;
}

int SqliteClearBindings(sqlite3_stmt *absl_nullable)
    __asm__("sqlite3_clear_bindings");
int SqliteClearBindings(sqlite3_stmt *absl_nullable) { return SQLITE_OK; }

int SqliteFinalize(sqlite3_stmt *absl_nullable p_stmt)
    __asm__("sqlite3_finalize");
int SqliteFinalize(sqlite3_stmt *absl_nullable p_stmt) {
  if (p_stmt == nullptr) return SQLITE_OK;
  g_sqlite.stmts[static_cast<size_t>(p_stmt->index)].in_use = false;
  return SQLITE_OK;
}

int SqliteExec(::sqlite3 *absl_nullable, const void *absl_nonnull z_sql,
               const void *absl_nullable, void *absl_nullable,
               void *absl_nullable *absl_nullable pz_err_msg)
    __asm__("sqlite3_exec");
int SqliteExec(::sqlite3 *absl_nullable, const void *absl_nonnull z_sql,
               const void *absl_nullable, void *absl_nullable,
               void *absl_nullable *absl_nullable pz_err_msg) {
  if (pz_err_msg != nullptr) *pz_err_msg = nullptr;
  std::string_view sql(static_cast<const char *>(z_sql));
  uint8_t write_id = 0;
  uint8_t sp_num = 0;
  StmtKind kind = ClassifySql(sql, write_id, sp_num);
  int dummy_row = 0;
  return ExecuteKind(kind, write_id, dummy_row, /*is_exec=*/true);
}

void SqliteFree(void *absl_nullable) __asm__("sqlite3_free");
void SqliteFree(void *absl_nullable) {}

const void *absl_nonnull SqliteSql(sqlite3_stmt *absl_nonnull p_stmt)
    __asm__("sqlite3_sql");
const void *absl_nonnull SqliteSql(sqlite3_stmt *absl_nonnull p_stmt) {
  return g_sqlite.stmts[static_cast<size_t>(p_stmt->index)].sql.data();
}

void *absl_nullable SqliteExpandedSql(sqlite3_stmt *absl_nullable)
    __asm__("sqlite3_expanded_sql");
void *absl_nullable SqliteExpandedSql(sqlite3_stmt *absl_nullable) {
  return nullptr;
}

::sqlite3 *absl_nonnull SqliteDbHandle(sqlite3_stmt *absl_nullable)
    __asm__("sqlite3_db_handle");
::sqlite3 *absl_nonnull SqliteDbHandle(sqlite3_stmt *absl_nullable) {
  return &g_db_handle;
}

int SqliteExtendedErrcode(::sqlite3 *absl_nullable)
    __asm__("sqlite3_extended_errcode");
int SqliteExtendedErrcode(::sqlite3 *absl_nullable) { return g_sqlite.last_rc; }

const void *absl_nonnull SqliteErrmsg(::sqlite3 *absl_nullable)
    __asm__("sqlite3_errmsg");
const void *absl_nonnull SqliteErrmsg(::sqlite3 *absl_nullable) {
  return "err";
}

const void *absl_nonnull SqliteErrstr(int) __asm__("sqlite3_errstr");
const void *absl_nonnull SqliteErrstr(int) { return "err"; }

int SqliteGetAutocommit(::sqlite3 *absl_nullable)
    __asm__("sqlite3_get_autocommit");
int SqliteGetAutocommit(::sqlite3 *absl_nullable) {
  return g_sqlite.in_tx ? 0 : 1;
}

int SqliteTxnState(::sqlite3 *absl_nullable,
                   const void *absl_nullable) __asm__("sqlite3_txn_state");
int SqliteTxnState(::sqlite3 *absl_nullable, const void *absl_nullable) {
  if (!g_sqlite.in_tx) return SQLITE_TXN_NONE;
  return g_sqlite.is_write_tx ? SQLITE_TXN_WRITE : SQLITE_TXN_READ;
}

sqlite3_stmt *absl_nullable SqliteNextStmt(
    ::sqlite3 *absl_nullable,
    sqlite3_stmt *absl_nullable p_stmt) __asm__("sqlite3_next_stmt");
sqlite3_stmt *absl_nullable SqliteNextStmt(::sqlite3 *absl_nullable,
                                           sqlite3_stmt *absl_nullable p_stmt) {
  constexpr int kKeptSlot = kSlotWriteBase + kKeptWriteId;
  constexpr int kDirectSlot = kSlotWriteBase + kDirectWriteId;
  if (p_stmt == nullptr) return &g_stmt_handles[static_cast<size_t>(kKeptSlot)];
  if (p_stmt->index == kKeptSlot) {
    return &g_stmt_handles[static_cast<size_t>(kDirectSlot)];
  }
  return nullptr;
}

int SqliteWalCheckpointV2(::sqlite3 *absl_nullable, const void *absl_nullable,
                          int, int *absl_nullable, int *absl_nullable)
    __asm__("sqlite3_wal_checkpoint_v2");
int SqliteWalCheckpointV2(::sqlite3 *absl_nullable, const void *absl_nullable,
                          int, int *absl_nullable, int *absl_nullable) {
  ++g_sqlite.checkpoints_run;
  if (g_sqlite.failed_tx_open) g_sqlite.checkpoint_in_failed_tx = true;
  if (g_sqlite.body_depth > 0 && !g_sqlite.in_tx) {
    g_sqlite.checkpoint_after_auto_rollback = true;
  }
  if (g_sqlite.in_tx) return FailWith(SQLITE_LOCKED);
  if (g_sqlite.sync_failed) g_sqlite.checkpoint_after_failed_sync = true;
  if (g_sqlite.allow_checkpoint_sync_fail && Either("checkpoint sync fail")) {
    return FailSync();
  }
  return SQLITE_OK;
}

const unsigned char *absl_nonnull SqliteColumnText(sqlite3_stmt *absl_nullable,
                                                   int)
    __asm__("sqlite3_column_text");
const unsigned char *absl_nonnull SqliteColumnText(sqlite3_stmt *absl_nullable,
                                                   int) {
  static constexpr unsigned char kWal[] = "wal";
  return kWal;
}

int SqliteColumnBytes(sqlite3_stmt *absl_nullable,
                      int) __asm__("sqlite3_column_bytes");
int SqliteColumnBytes(sqlite3_stmt *absl_nullable, int) { return kWalBytes; }

int SqliteColumnInt(sqlite3_stmt *absl_nullable,
                    int) __asm__("sqlite3_column_int");
int SqliteColumnInt(sqlite3_stmt *absl_nullable, int) {
  return kDefaultAutocheckpoint;
}

// --- Abseil Status / Log / StrCat / statement_cache_ stubs -----------------

void StubSetPayload(absl::Status *absl_nonnull, std::string_view,
                    const absl::Cord &) __asm__(
    "_ZN4absl12lts_202608176Status10SetPayloadENSt3__117basic_string_viewIcNS2_"
    "11char_traitsIcEEEENS0_4CordE");
void StubSetPayload(absl::Status *absl_nonnull, std::string_view,
                    const absl::Cord &) {}

bool StubIsStorageFailure(const absl::Status &) __asm__(
    "_ZN7bedrock7sqlite316IsStorageFailureERKN4absl12lts_202608176StatusE");
// The caller has the status of the call before.
bool StubIsStorageFailure(const absl::Status &) {
  return g_sqlite.last_rc == SQLITE_IOERR_FSYNC;
}

uintptr_t StubAddSourceLocation(uintptr_t rep, std::source_location) __asm__(
    "_ZN4absl12lts_202608176Status21AddSourceLocationImplEmNSt3__115source_"
    "locationE");
uintptr_t StubAddSourceLocation(uintptr_t rep, std::source_location) {
  return rep;
}

absl::Status StubJoinMessage(absl::Status s, std::string_view, int) __asm__(
    "_ZN4absl12lts_2026081715status_internal37StatusPrivateAccessorForStatus"
    "Builder19JoinMessageToStatusENS0_6StatusENSt3__117basic_string_viewIcNS4_"
    "11char_traitsIcEEEENS0_16MessageJoinStyleE");
absl::Status StubJoinMessage(absl::Status s, std::string_view, int) {
  return s;
}

void LogLiteral(void *absl_nonnull, std::string_view) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessage19CopyToEncodedBufferI"
    "LNS2_10StringTypeE0EEEvNSt3__117basic_string_viewIcNS5_11char_traitsIc"
    "EEEE");
void LogLiteral(void *absl_nonnull, std::string_view) {}

void *absl_nonnull
LogStatus(void *absl_nonnull message, const absl::Status &) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessagelsINS0_6StatusEEERS2_R"
    "KT_");
void *absl_nonnull LogStatus(void *absl_nonnull message, const absl::Status &) {
  return message;
}

void LogFlush(void *absl_nonnull) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessage5FlushEv");
void LogFlush(void *absl_nonnull) {}

void LogEnd(void *absl_nonnull) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessageD1Ev");
void LogEnd(void *absl_nonnull) {}

void LogStartError(void *absl_nonnull, const void *absl_nonnull, int) __asm__(
    "_ZN4absl12lts_2026081712log_internal10LogMessageC1EPKciNS2_8ErrorTagE");
void LogStartError(void *absl_nonnull, const void *absl_nonnull, int) {}

void *absl_nonnull
StreamStatus(void *absl_nonnull stream, const absl::Status &) __asm__(
    "_ZN4absl12lts_20260817lsERNSt3__113basic_ostreamIcNS1_11char_traitsIcE"
    "EEERKNS0_6StatusE");
void *absl_nonnull StreamStatus(void *absl_nonnull stream,
                                const absl::Status &) {
  return stream;
}

void *absl_nonnull FastInt(int32_t v, void *absl_nonnull buffer) __asm__(
    "_ZN4absl12lts_2026081716numbers_internal15FastIntToBufferEiPc");
void *absl_nonnull FastInt(int32_t v, void *absl_nonnull buffer) {
  std::span<char> out = SpanOf(static_cast<char *absl_nonnull>(buffer), 2);
  out[0] = static_cast<char>('0' + (v % kDecimalBase));
  return &out[1];
}

std::string StrCat2(const absl::AlphaNum &a, const absl::AlphaNum &b) __asm__(
    "_ZN4absl12lts_202608176StrCatERKNS0_8AlphaNumES3_");
std::string StrCat2(const absl::AlphaNum &a, const absl::AlphaNum &b) {
  std::string_view pa = a.Piece();
  std::string_view pb = b.Piece();
  if (Equals(pa, "ROLLBACK TO SAVEPOINT sp_")) pa = "RB_SP_";
  std::string out;
  out.append(pa.data(), pa.size());
  out.append(pb.data(), pb.size());
  return out;
}

FakeCacheIter CacheFind(const void *absl_nonnull,
                        const std::string_view &key) __asm__(
    "_ZN4absl12lts_2026081718container_internal12raw_hash_setINS1_"
    "17FlatHashMapPolicyINSt3__112basic_stringIcNS4_11char_traitsIcEENS4_"
    "9allocatorIcEEEENS4_10unique_ptrIN7bedrock7sqlite39StatementENS4_14default_"
    "deleteISE_EEEEEEJEE4findINS4_17basic_string_viewIcS7_EEEENSJ_"
    "8iteratorERKT_");
FakeCacheIter CacheFind(const void *absl_nonnull, const std::string_view &key) {
  FakeCacheSlot &slot = g_cache[static_cast<size_t>(CacheSlotFor(key))];
  if (slot.in_use) return {.ctrl = &g_full_ctrl, .slot = slot.ptr()};
  return {.ctrl = nullptr, .slot = nullptr};
}

std::pair<FakeCacheIter, bool> CacheEmplace(
    const void *absl_nullable const *absl_nonnull, const std::string &key,
    const std::piecewise_construct_t &,
    std::tuple<std::string &&> *absl_nonnull,
    std::tuple<std::unique_ptr<sqlite3::Statement> &&> *absl_nonnull val_tuple)
    __asm__(
        "_ZNK4absl12lts_2026081718container_internal12raw_hash_setINS1_"
        "17FlatHashMapPolicyINSt3__112basic_stringIcNS4_11char_traitsIcEENS4_"
        "9allocatorIcEEEENS4_10unique_ptrIN7bedrock7sqlite39StatementENS4_"
        "14default_deleteISE_EEEEEEJEE19EmplaceDecomposableclISA_JRKNS4_"
        "21piecewise_construct_tENS4_5tupleIJOSA_EEENSP_IJOSH_EEEEEENS4_"
        "4pairINSJ_8iteratorEbEERKT_DpOT0_");
std::pair<FakeCacheIter, bool> CacheEmplace(
    const void *absl_nullable const *absl_nonnull, const std::string &key,
    const std::piecewise_construct_t &,
    std::tuple<std::string &&> *absl_nonnull,
    std::tuple<std::unique_ptr<sqlite3::Statement> &&> *absl_nonnull
        val_tuple) {
  std::string_view k(key.data(), key.size());
  FakeCacheSlot &slot = g_cache[static_cast<size_t>(CacheSlotFor(k))];
  if (slot.in_use) {
    return {FakeCacheIter{.ctrl = &g_full_ctrl, .slot = slot.ptr()}, false};
  }
  slot.in_use = true;
  slot.pair.stmt = std::get<0>(*val_tuple).release();
  return {FakeCacheIter{.ctrl = &g_full_ctrl, .slot = slot.ptr()}, true};
}

// NOLINTEND(misc-use-internal-linkage,modernize-use-string-view)

}  // namespace bedrock
