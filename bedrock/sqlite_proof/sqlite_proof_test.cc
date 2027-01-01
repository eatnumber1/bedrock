// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Proofs of bedrock/sqlite.cc's transaction-unwind safety over stand-ins for
// SQLite's C interface (proof_only/sqlite_stubs.cc).
//
// Bounded to 3 top-level calls and nesting depth 2 (all abstract states of
// savepoint_depth_, undo_failed_, in_tx, and sync_full are reachable in 1
// step). Proves that no OK write outside a Transaction() or in a committed
// Transaction() is ever undone, no aborted write commits, and no caller SQL or
// Checkpoint() reaches SQLite while a failed transaction is open or after
// SQLite ended a body's transaction by itself.
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/sqlite.h"
#include "bedrock/sqlite_proof/fake_sqlite.h"

namespace bedrock {
namespace {

using sqlite3::Connection;
using sqlite3::ConnectionFactory;
using sqlite3::Durability;
using sqlite3::Statement;

// Distinct write IDs W0..W7 so each write occupies a unique bit in bitmasks.
constexpr int kWriteCount = 8;
constexpr int kWrite0 = 0;  // first write in a transaction or pre-op
constexpr int kWrite1 = 1;  // second write (or test write after rollback)
constexpr int kWrite2 = 2;  // mid-step write
constexpr int kWrite3 = 3;  // final recovery write
constexpr int kKeptWriteId = 6;  // pre-prepared cached Statement* (W6)
constexpr int kDirectWriteId = 7;  // pre-prepared Statement::Prepare (W7)

constexpr std::array<std::string_view, kWriteCount> kWriteSql = {
    "W0", "W1", "W2", "W3", "W4", "W5", "W6", "W7"};

// Public entry points indexed 0..7 for symbolic choice.
constexpr uint32_t kOpExec = 0;  // Connection::Exec
constexpr uint32_t kOpExecScript = 1;  // Connection::ExecScript
constexpr uint32_t kOpPrepared = 2;  // Connection::Prepared + ExecuteOnce
constexpr uint32_t kOpKept = 3;  // kept Statement* + ExecuteOnce
constexpr uint32_t kOpDirect = 4;  // kept Statement::Prepare + ExecuteOnce
constexpr uint32_t kOpFreshPrepare = 5;  // fresh Statement::Prepare
constexpr uint32_t kOpCheckpoint = 6;  // Connection::Checkpoint
constexpr uint32_t kOpKeptStep = 7;  // kept Statement* + Step + Reset
constexpr uint32_t kThreeChoices = 3;  // max index for 4-way choice (0..3)
constexpr size_t kFourChoices = 4;  // size of 4-way choice table

// First-step kinds for CheckTopLevelSequence.
constexpr int kFirstTx = 0;  // start with Transaction()
constexpr int kFirstReadTx = 1;  // start with ReadTransaction()
constexpr int kFirstWriteThenTx = 2;  // direct write then Transaction()

struct Spec {
  uint32_t expected_committed = 0;
  std::array<uint32_t, kMaxSavepoints + 1> scope_writes = {};

  void RecordWriteOk(int write_id) {
    uint32_t bit = uint32_t{1} << static_cast<uint32_t>(write_id);
    if (g_sqlite.body_depth == 0) {
      expected_committed |= bit;
    } else {
      scope_writes[static_cast<size_t>(g_sqlite.body_depth)] |= bit;
    }
  }
};

struct Harness {
  Connection conn;
  Statement *absl_nonnull kept;
  Statement direct;
};

Harness OpenHarness() {
  g_sqlite = {};
  absl::StatusOr<Connection> conn = ConnectionFactory{.path = "db"}.Open();
  EXPECT_TRUE(conn.ok());
  absl::StatusOr<Statement *> kept = conn->Prepared("W6");
  EXPECT_TRUE(kept.ok());
  absl::StatusOr<Statement> direct = Statement::Prepare(*conn, "W7");
  EXPECT_TRUE(direct.ok());
  return Harness{
      .conn = std::move(*conn),
      .kept = *kept,
      .direct = std::move(*direct),
  };
}

absl::Status AbortError() { return {absl::StatusCode::kCancelled, ""}; }

absl::Status RunWriteStatus(absl::Status s, int write_id, Spec &spec) {
  if (s.ok()) spec.RecordWriteOk(write_id);
  return s;
}

absl::Status RunPreparedWrite(Connection &conn, std::string_view sql,
                              int write_id, Spec &spec) {
  absl::StatusOr<Statement *> stmt = conn.Prepared(sql);
  if (!stmt.ok()) return stmt.status();
  return RunWriteStatus((*stmt)->ExecuteOnce(), write_id, spec);
}

absl::Status RunFreshPrepareWrite(Connection &conn, std::string_view sql,
                                  int write_id, Spec &spec) {
  absl::StatusOr<Statement> fresh = Statement::Prepare(conn, sql);
  if (!fresh.ok()) return fresh.status();
  return RunWriteStatus(fresh->ExecuteOnce(), write_id, spec);
}

absl::Status RunKeptStepWrite(Statement *absl_nonnull kept, Spec &spec) {
  absl::StatusOr<bool> row = kept->Step();
  absl::Status reset = kept->Reset();
  if (!row.ok()) return row.status();
  if (!reset.ok()) return reset;
  spec.RecordWriteOk(kKeptWriteId);
  return absl::OkStatus();
}

absl::Status RunPublicOp(Harness &h, uint32_t op, int write_id, Spec &spec) {
  std::string_view sql = kWriteSql[static_cast<size_t>(write_id)];
  switch (op) {
    case kOpExec:
      return RunWriteStatus(h.conn.Exec(sql), write_id, spec);
    case kOpExecScript:
      return RunWriteStatus(h.conn.ExecScript(sql), write_id, spec);
    case kOpPrepared:
      return RunPreparedWrite(h.conn, sql, write_id, spec);
    case kOpKept:
      return RunWriteStatus(h.kept->ExecuteOnce(), kKeptWriteId, spec);
    case kOpDirect:
      return RunWriteStatus(h.direct.ExecuteOnce(), kDirectWriteId, spec);
    case kOpFreshPrepare:
      return RunFreshPrepareWrite(h.conn, sql, write_id, spec);
    case kOpCheckpoint:
      return h.conn.Checkpoint();
    case kOpKeptStep:
      return RunKeptStepWrite(h.kept, spec);
    default:
      return absl::OkStatus();
  }
}

void CheckInvariants(const Spec &spec) {
  EXPECT_FALSE(g_sqlite.caller_sql_in_failed_tx);
  EXPECT_FALSE(g_sqlite.caller_sql_after_auto_rollback);
  EXPECT_FALSE(g_sqlite.checkpoint_in_failed_tx);
  EXPECT_FALSE(g_sqlite.checkpoint_after_auto_rollback);
  if (g_sqlite.body_depth == 0) {
    EXPECT_EQ(g_sqlite.committed_writes, spec.expected_committed);
  }
}

void TriggerFailedRollback(Connection &conn, Spec &spec) {
  g_sqlite.force_rollback_fail = true;
  absl::Status tx = conn.Transaction([&] {
    ++g_sqlite.body_depth;
    absl::Status w = RunWriteStatus(conn.Exec("W0"), kWrite0, spec);
    --g_sqlite.body_depth;
    return w.ok() ? AbortError() : w;
  });
  spec.scope_writes[1] = 0;
  g_sqlite.force_rollback_fail = false;
  if (!tx.ok() && g_sqlite.in_tx) g_sqlite.failed_tx_open = true;
}

void RecoverWithPrepared(Connection &conn) {
  g_sqlite.allow_prepare_fail = false;
  g_sqlite.allow_rollback_fail = false;
  g_sqlite.allow_step_fail = false;
  absl::StatusOr<Statement *> r = conn.Prepared("R0");
  EXPECT_TRUE(r.ok() || !r.ok());
}

absl::Status RunAfterFailedRollback(uint32_t op, bool check_checkpoint_closed) {
  Harness h = OpenHarness();
  Spec spec;
  TriggerFailedRollback(h.conn, spec);

  g_sqlite.allow_rollback_fail = true;
  absl::Status s = RunPublicOp(h, op, kWrite1, spec);
  if (check_checkpoint_closed && s.ok()) EXPECT_FALSE(g_sqlite.in_tx);
  RecoverWithPrepared(h.conn);
  CheckInvariants(spec);
  return s;
}

uint32_t PickFrom4(uint32_t which, std::array<uint32_t, kFourChoices> choices) {
  return choices[static_cast<size_t>(which)];
}

// An OK Durability::kSync transaction leaves no frame of the log unsynced, of
// its own or of the commit before it, also if it changed nothing.
PROOF(SqliteProofTest, AnOkSyncTransactionLeavesNoUnsyncedFrame) {
  Harness h = OpenHarness();
  g_sqlite.allow_unchanged_commit = true;
  g_sqlite.allow_log_sync_fail = true;
  g_sqlite.allow_commit_fail = true;
  g_sqlite.allow_pragma_fail = true;
  EXPECT_TRUE(h.conn.Exec("W0").ok());

  absl::Status tx = h.conn.Transaction(
      [&] {
        if (Either("body writes")) return h.conn.Exec("W1");
        return Either("body fails") ? AbortError() : absl::OkStatus();
      },
      Durability::kSync);

  if (tx.ok()) EXPECT_FALSE(g_sqlite.unsynced);
  SOMETIMES(tx.ok() && g_sqlite.log_syncs == 0);
  SOMETIMES(tx.ok() && g_sqlite.log_syncs == 1);
  SOMETIMES(!tx.ok());
}

// One of the calls that sync the log: a kSync transaction, a durable point, or
// a commit, or a Checkpoint(), whose checkpoint syncs it. Each sync may fail.
absl::Status SyncOnce(Connection &conn) {
  switch (Any32UpTo("sync_way", kThreeChoices)) {
    case 0:
      return conn.Transaction([&] { return conn.Exec("W1"); },
                              Durability::kSync);
    case 1:
      return conn.MakeDurable();
    case 2:
      return conn.Exec("W1");
    default:
      return conn.Checkpoint();
  }
}

// After a failed sync of the log no checkpoint runs: its own sync would return
// 0, and it would copy frames that the disk may lack into the database file.
PROOF(SqliteProofTest, NoCheckpointFollowsAFailedSync) {
  Harness h = OpenHarness();
  g_sqlite.allow_log_sync_fail = true;
  g_sqlite.allow_commit_sync_fail = true;
  g_sqlite.allow_checkpoint_sync_fail = true;
  g_sqlite.allow_long_log = true;
  absl::Status first = SyncOnce(h.conn);
  bool failed = g_sqlite.sync_failed;
  EXPECT_EQ(h.conn.StorageFailure().ok(), !failed);

  EXPECT_TRUE(h.conn.Exec("W2").ok());
  absl::Status last = h.conn.Checkpoint();

  EXPECT_FALSE(g_sqlite.checkpoint_after_failed_sync);
  if (failed) EXPECT_FALSE(last.ok());
  SOMETIMES(failed && first.ok());
  SOMETIMES(failed && !first.ok());
  SOMETIMES(last.ok() && g_sqlite.checkpoints_run == 3);
}

// Fault (a): ExecScript after a failed ROLLBACK.
PROOF(SqliteProofTest, AfterFailedRollbackExecScript) {
  absl::Status s = RunAfterFailedRollback(kOpExecScript, false);
  SOMETIMES(s.ok());
  SOMETIMES(!s.ok());
}

// Fault (b): kept Statement*, kept Statement::Prepare, fresh
// Statement::Prepare, and kept->Step() after a failed ROLLBACK.
PROOF(SqliteProofTest, AfterFailedRollbackStatements) {
  uint32_t op =
      PickFrom4(Any32UpTo("stmt_way", kThreeChoices),
                {kOpKept, kOpDirect, kOpFreshPrepare, kOpKeptStep});
  absl::Status s = RunAfterFailedRollback(op, false);
  SOMETIMES(s.ok());
  SOMETIMES(!s.ok());
}

// Fault (c): Checkpoint after a failed ROLLBACK.
PROOF(SqliteProofTest, AfterFailedRollbackCheckpoint) {
  absl::Status s = RunAfterFailedRollback(kOpCheckpoint, true);
  SOMETIMES(s.ok());
  SOMETIMES(!s.ok());
}

// Prepare failures at any time across Exec, Prepared, Statement::Prepare, and
// Checkpoint after a failed ROLLBACK.
PROOF(SqliteProofTest, AfterFailedRollbackPreparedAndPrepareFail) {
  Harness h = OpenHarness();
  Spec spec;
  TriggerFailedRollback(h.conn, spec);

  g_sqlite.allow_prepare_fail = true;
  g_sqlite.allow_rollback_fail = true;
  uint32_t op =
      PickFrom4(Any32UpTo("prep_way", kThreeChoices),
                {kOpExec, kOpPrepared, kOpFreshPrepare, kOpCheckpoint});
  absl::Status s = RunPublicOp(h, op, kWrite1, spec);
  RecoverWithPrepared(h.conn);
  CheckInvariants(spec);
  SOMETIMES(s.ok());
  SOMETIMES(!s.ok());
}

absl::Status RunTxOrReadTxAfterRollback(Connection &conn, Spec &spec) {
  if (Either("use_tx")) {
    absl::Status s = conn.Transaction([&] {
      ++g_sqlite.body_depth;
      absl::Status w = RunWriteStatus(conn.Exec("W1"), kWrite1, spec);
      --g_sqlite.body_depth;
      return w;
    });
    if (s.ok()) spec.expected_committed |= spec.scope_writes[1];
    return s;
  }
  return conn.ReadTransaction([&] {
    ++g_sqlite.body_depth;
    absl::Status r = conn.Exec("R0");
    --g_sqlite.body_depth;
    return r;
  });
}

PROOF(SqliteProofTest, AfterFailedRollbackTxAndReadTx) {
  Harness h = OpenHarness();
  Spec spec;
  TriggerFailedRollback(h.conn, spec);

  g_sqlite.allow_rollback_fail = true;
  g_sqlite.allow_step_fail = true;
  g_sqlite.allow_auto_rollback = true;
  absl::Status s = RunTxOrReadTxAfterRollback(h.conn, spec);
  spec.scope_writes[1] = 0;
  if (!s.ok() && g_sqlite.in_tx) g_sqlite.failed_tx_open = true;
  CheckInvariants(spec);

  RecoverWithPrepared(h.conn);
  CheckInvariants(spec);
  SOMETIMES(s.ok());
  SOMETIMES(!s.ok());
}

void RunFirstTxStep(Connection &conn, Spec &spec, bool &saw_failed_tx,
                    bool &saw_committed_write) {
  Durability dur = Either("sync") ? Durability::kSync : Durability::kNormal;
  absl::Status tx = conn.Transaction(
      [&] {
        ++g_sqlite.body_depth;
        absl::Status w = RunWriteStatus(conn.Exec("W1"), kWrite1, spec);
        bool abort_body = Either("abort_body");
        --g_sqlite.body_depth;
        if (!w.ok()) return w;
        return abort_body ? AbortError() : absl::OkStatus();
      },
      dur);
  if (tx.ok()) {
    spec.expected_committed |= spec.scope_writes[1];
    if (spec.scope_writes[1] != 0) saw_committed_write = true;
  } else if (g_sqlite.in_tx) {
    g_sqlite.failed_tx_open = true;
    saw_failed_tx = true;
  }
  spec.scope_writes[1] = 0;
}

void RunFirstReadTxStep(Connection &conn, Spec &spec, bool &saw_failed_tx) {
  absl::Status rt = conn.ReadTransaction([&] {
    ++g_sqlite.body_depth;
    absl::Status s =
        Either("read_tx_write") ? conn.Exec("W1") : conn.Exec("R0");
    --g_sqlite.body_depth;
    return s;
  });
  if (!rt.ok() && g_sqlite.in_tx) {
    g_sqlite.failed_tx_open = true;
    saw_failed_tx = true;
  }
  spec.scope_writes[1] = 0;
}

void CheckTopLevelSequence(int first_kind, uint32_t pre_lo, uint32_t pre_hi,
                           uint32_t op_lo, uint32_t op_hi, bool &saw_failed_tx,
                           bool &saw_committed_write) {
  Harness h = OpenHarness();
  Spec spec;

  g_sqlite.allow_rollback_fail = true;
  g_sqlite.allow_step_fail = true;
  g_sqlite.allow_commit_fail = true;
  g_sqlite.allow_auto_rollback = true;
  g_sqlite.allow_pragma_fail = true;

  if (first_kind == kFirstWriteThenTx) {
    uint32_t pre_op = pre_lo + Any32UpTo("pre_op", pre_hi - pre_lo);
    if (RunPublicOp(h, pre_op, kWrite0, spec).ok()) saw_committed_write = true;
    CheckInvariants(spec);
  }
  if (first_kind == kFirstReadTx) {
    RunFirstReadTxStep(h.conn, spec, saw_failed_tx);
  } else {
    RunFirstTxStep(h.conn, spec, saw_failed_tx, saw_committed_write);
  }
  CheckInvariants(spec);

  uint32_t op = op_lo + Any32UpTo("mid_op", op_hi - op_lo);
  if (RunPublicOp(h, op, kWrite2, spec).ok() && op != kOpCheckpoint) {
    saw_committed_write = true;
  }
  CheckInvariants(spec);

  g_sqlite.allow_rollback_fail = false;
  absl::Status tail = RunWriteStatus(h.conn.Exec("W3"), kWrite3, spec);
  EXPECT_TRUE(tail.ok() || !tail.ok());
  CheckInvariants(spec);
}

PROOF(SqliteProofTest, TopLevelAfterTxExecAndScript) {
  bool saw_failed_tx = false;
  bool saw_committed_write = false;
  CheckTopLevelSequence(kFirstTx, 0, 0, kOpExec, kOpExecScript, saw_failed_tx,
                        saw_committed_write);
  SOMETIMES(saw_failed_tx);
  SOMETIMES(saw_committed_write);
}

PROOF(SqliteProofTest, TopLevelAfterTxPreparedAndKept) {
  bool saw_failed_tx = false;
  bool saw_committed_write = false;
  CheckTopLevelSequence(kFirstTx, 0, 0, kOpPrepared, kOpKept, saw_failed_tx,
                        saw_committed_write);
  SOMETIMES(saw_failed_tx);
  SOMETIMES(saw_committed_write);
}

PROOF(SqliteProofTest, TopLevelAfterTxDirectAndFreshStmt) {
  bool saw_failed_tx = false;
  bool saw_committed_write = false;
  CheckTopLevelSequence(kFirstTx, 0, 0, kOpDirect, kOpFreshPrepare,
                        saw_failed_tx, saw_committed_write);
  SOMETIMES(saw_failed_tx);
  SOMETIMES(saw_committed_write);
}

PROOF(SqliteProofTest, TopLevelAfterTxCheckpointAndStep) {
  bool saw_failed_tx = false;
  bool saw_committed_write = false;
  CheckTopLevelSequence(kFirstTx, 0, 0, kOpCheckpoint, kOpKeptStep,
                        saw_failed_tx, saw_committed_write);
  SOMETIMES(saw_failed_tx);
  SOMETIMES(saw_committed_write);
}

PROOF(SqliteProofTest, TopLevelAfterReadTxExecScript) {
  bool saw_failed_tx = false;
  bool saw_committed_write = false;
  CheckTopLevelSequence(kFirstReadTx, 0, 0, kOpExec, kOpExecScript,
                        saw_failed_tx, saw_committed_write);
  SOMETIMES(saw_failed_tx);
  SOMETIMES(saw_committed_write);
}

PROOF(SqliteProofTest, TopLevelAfterReadTxStatements) {
  bool saw_failed_tx = false;
  bool saw_committed_write = false;
  CheckTopLevelSequence(kFirstReadTx, 0, 0, kOpKept, kOpDirect, saw_failed_tx,
                        saw_committed_write);
  SOMETIMES(saw_failed_tx);
  SOMETIMES(saw_committed_write);
}

PROOF(SqliteProofTest, TopLevelAfterReadTxPrepCheckpoint) {
  bool saw_failed_tx = false;
  bool saw_committed_write = false;
  CheckTopLevelSequence(kFirstReadTx, 0, 0, kOpFreshPrepare, kOpCheckpoint,
                        saw_failed_tx, saw_committed_write);
  SOMETIMES(saw_failed_tx);
  SOMETIMES(saw_committed_write);
}

PROOF(SqliteProofTest, TopLevelCommittedWriteSurvivesA) {
  bool saw_failed_tx = false;
  bool saw_committed_write = false;
  CheckTopLevelSequence(kFirstWriteThenTx, kOpExec, kOpExecScript, kOpExec,
                        kOpExecScript, saw_failed_tx, saw_committed_write);
  SOMETIMES(saw_failed_tx);
  SOMETIMES(saw_committed_write);
}

PROOF(SqliteProofTest, TopLevelCommittedWriteSurvivesB) {
  bool saw_failed_tx = false;
  bool saw_committed_write = false;
  CheckTopLevelSequence(kFirstWriteThenTx, kOpKept, kOpDirect, kOpKept,
                        kOpDirect, saw_failed_tx, saw_committed_write);
  SOMETIMES(saw_failed_tx);
  SOMETIMES(saw_committed_write);
}

void RunInnerSavepointOrWrite(Connection &conn, Spec &spec,
                              bool &saw_nested_ok) {
  if (!Either("nested")) {
    absl::Status w1 = RunWriteStatus(conn.Exec("W1"), kWrite1, spec);
    EXPECT_TRUE(w1.ok() || !w1.ok());
    return;
  }
  absl::Status inner = conn.Transaction([&] {
    ++g_sqlite.body_depth;
    absl::Status w1 = RunWriteStatus(conn.Exec("W1"), kWrite1, spec);
    bool abort_inner = Either("abort_inner");
    --g_sqlite.body_depth;
    if (!w1.ok()) return w1;
    return abort_inner ? AbortError() : absl::OkStatus();
  });
  if (inner.ok()) {
    spec.scope_writes[1] |= spec.scope_writes[2];
    saw_nested_ok = true;
  } else if (g_sqlite.in_tx && g_sqlite.sp_depth > 0) {
    g_sqlite.failed_tx_open = true;
  }
  spec.scope_writes[2] = 0;
}

void FinishOuterTx(const absl::Status &outer, Spec &spec) {
  if (outer.ok()) {
    spec.expected_committed |= spec.scope_writes[1];
  } else if (g_sqlite.in_tx) {
    g_sqlite.failed_tx_open = true;
  }
  spec.scope_writes[1] = 0;
  CheckInvariants(spec);
}

void CheckNestedAndAutoRollback(uint32_t op_lo, uint32_t op_hi,
                                bool &saw_auto_rollback, bool &saw_nested_ok) {
  Harness h = OpenHarness();
  Spec spec;

  g_sqlite.allow_rollback_fail = true;
  g_sqlite.allow_step_fail = true;
  g_sqlite.allow_commit_fail = true;
  g_sqlite.allow_auto_rollback = true;

  absl::Status outer = h.conn.Transaction([&] {
    ++g_sqlite.body_depth;
    absl::Status w0 = RunWriteStatus(h.conn.Exec("W0"), kWrite0, spec);
    if (!w0.ok()) {
      --g_sqlite.body_depth;
      return w0;
    }
    RunInnerSavepointOrWrite(h.conn, spec, saw_nested_ok);
    if (!g_sqlite.in_tx) g_sqlite.saw_auto_rollback = true;

    uint32_t op = op_lo + Any32UpTo("after_in_body", op_hi - op_lo);
    absl::Status after = RunPublicOp(h, op, kWrite2, spec);
    EXPECT_TRUE(after.ok() || !after.ok());
    bool return_ok = Either("outer_return_ok");
    --g_sqlite.body_depth;
    return return_ok ? absl::OkStatus() : AbortError();
  });

  saw_auto_rollback = g_sqlite.saw_auto_rollback;
  FinishOuterTx(outer, spec);
  RecoverWithPrepared(h.conn);
  CheckInvariants(spec);
}

PROOF(SqliteProofTest, NestedBodyExecAndScript) {
  bool saw_auto_rollback = false;
  bool saw_nested_ok = false;
  CheckNestedAndAutoRollback(kOpExec, kOpPrepared, saw_auto_rollback,
                             saw_nested_ok);
  SOMETIMES(saw_auto_rollback);
  SOMETIMES(saw_nested_ok);
}

PROOF(SqliteProofTest, NestedBodyStatements) {
  bool saw_auto_rollback = false;
  bool saw_nested_ok = false;
  CheckNestedAndAutoRollback(kOpKept, kOpFreshPrepare, saw_auto_rollback,
                             saw_nested_ok);
  SOMETIMES(saw_auto_rollback);
  SOMETIMES(saw_nested_ok);
}

PROOF(SqliteProofTest, NestedBodyCheckpointAndStep) {
  bool saw_auto_rollback = false;
  bool saw_nested_ok = false;
  CheckNestedAndAutoRollback(kOpCheckpoint, kOpKeptStep, saw_auto_rollback,
                             saw_nested_ok);
  SOMETIMES(saw_auto_rollback);
  SOMETIMES(saw_nested_ok);
}

void RunNestedAfterWrite(Connection &conn, Spec &spec, bool &saw_auto_rollback,
                         bool &saw_nested_ok) {
  absl::Status w1 = RunWriteStatus(conn.Exec("W1"), kWrite1, spec);
  EXPECT_TRUE(w1.ok() || !w1.ok());
  if (!g_sqlite.in_tx) saw_auto_rollback = true;

  absl::Status inner = conn.Transaction([&] {
    ++g_sqlite.body_depth;
    absl::Status w2 = RunWriteStatus(conn.Exec("W2"), kWrite2, spec);
    --g_sqlite.body_depth;
    return w2;
  });
  if (inner.ok()) {
    spec.scope_writes[1] |= spec.scope_writes[2];
    saw_nested_ok = true;
  } else if (g_sqlite.in_tx && g_sqlite.sp_depth > 0) {
    g_sqlite.failed_tx_open = true;
  }
  spec.scope_writes[2] = 0;
}

PROOF(SqliteProofTest, NestedBodyNestedTx) {
  Harness h = OpenHarness();
  Spec spec;

  g_sqlite.allow_rollback_fail = true;
  g_sqlite.allow_step_fail = true;
  g_sqlite.allow_commit_fail = true;
  g_sqlite.allow_auto_rollback = true;

  bool saw_auto_rollback = false;
  bool saw_nested_ok = false;

  absl::Status outer = h.conn.Transaction([&] {
    ++g_sqlite.body_depth;
    absl::Status w0 = RunWriteStatus(h.conn.Exec("W0"), kWrite0, spec);
    if (!w0.ok()) {
      --g_sqlite.body_depth;
      return w0;
    }
    RunNestedAfterWrite(h.conn, spec, saw_auto_rollback, saw_nested_ok);
    bool return_ok = Either("outer_return_ok");
    --g_sqlite.body_depth;
    return return_ok ? absl::OkStatus() : AbortError();
  });

  FinishOuterTx(outer, spec);
  RecoverWithPrepared(h.conn);
  CheckInvariants(spec);

  SOMETIMES(saw_auto_rollback);
  SOMETIMES(saw_nested_ok);
}

}  // namespace
}  // namespace bedrock
