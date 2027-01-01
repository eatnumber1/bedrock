// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// State of the stand-in for SQLite's C interface (proof_only/sqlite_stubs.cc),
// for proving bedrock/sqlite.cc under crux-llvm.
#ifndef BEDROCK_SQLITE_PROOF_FAKE_SQLITE_H_
#define BEDROCK_SQLITE_PROOF_FAKE_SQLITE_H_

#include <array>
#include <cstddef>
#include <cstdint>

namespace bedrock {

// Distinct statement slots (one per modeled SQL kind/id: 19 control/read + 8
// writes + 1 fallback).
constexpr int kMaxStmts = 28;
// Maximum savepoint nesting depth modeled in a proof.
constexpr int kMaxSavepoints = 4;
// Buffer length for short SQL text kept for sqlite3_sql().
constexpr size_t kMaxSqlBytes = 32;

enum class StmtKind : uint8_t {
  kNone = 0,
  kBegin,
  kBeginImmediate,
  kCommit,
  kRollback,
  kSavepoint,
  kReleaseSavepoint,
  kRollbackToSavepoint,
  kPragmaSyncFull,
  kPragmaSyncNormal,
  kPragmaJournalMode,
  kPragmaAutocheckpoint,
  kPragmaOther,
  kWrite,
  kRead,
};

struct FakeStmt {
  bool in_use = false;
  bool active = false;
  StmtKind kind = StmtKind::kNone;
  uint8_t write_id = 0;
  uint8_t sp_num = 0;
  int row_step = 0;
  std::array<char, kMaxSqlBytes> sql = {};
};

struct FakeSqlite {
  bool open = false;
  bool in_tx = false;
  bool is_write_tx = false;
  int sp_depth = 0;
  uint32_t tx_writes = 0;
  std::array<uint32_t, kMaxSavepoints> sp_writes = {};
  uint32_t committed_writes = 0;
  bool sync_full = false;
  // Whether the log has frames that no sync has followed.
  bool unsynced = false;
  // The syncs of the log that were asked for outside a COMMIT.
  int log_syncs = 0;
  int last_rc = 0;
  uint32_t data_version = 1;

  // Fault injection controls (non-deterministic via Either when enabled).
  bool allow_prepare_fail = false;
  bool allow_rollback_fail = false;
  bool allow_step_fail = false;
  bool allow_commit_fail = false;
  bool allow_auto_rollback = false;
  bool allow_pragma_fail = false;
  bool allow_log_sync_fail = false;
  bool allow_unchanged_commit = false;
  // A COMMIT's own sync of the log, and a checkpoint's.
  bool allow_commit_sync_fail = false;
  bool allow_checkpoint_sync_fail = false;
  // A commit may leave the log long enough for a checkpoint.
  bool allow_long_log = false;
  bool force_rollback_fail = false;
  bool force_auto_rollback = false;

  // Protocol observations recorded by the stand-in.
  int body_depth = 0;
  bool failed_tx_open = false;
  bool caller_sql_in_failed_tx = false;
  bool caller_sql_after_auto_rollback = false;
  bool checkpoint_in_failed_tx = false;
  bool checkpoint_after_auto_rollback = false;
  // A sync of the log or of the database file has failed.
  bool sync_failed = false;
  bool checkpoint_after_failed_sync = false;
  bool saw_auto_rollback = false;
  int rollback_attempts = 0;
  int checkpoints_run = 0;

  std::array<FakeStmt, kMaxStmts> stmts = {};
};

// Named proof_ so that llvm-extract keeps its definition.
inline FakeSqlite g_sqlite __asm__("proof_fake_sqlite") = {};

}  // namespace bedrock

#endif  // BEDROCK_SQLITE_PROOF_FAKE_SQLITE_H_
