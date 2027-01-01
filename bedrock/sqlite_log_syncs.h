// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_SQLITE_LOG_SYNCS_H_
#define BEDROCK_SQLITE_LOG_SYNCS_H_

#include <sqlite3.h>

#include "absl/functional/function_ref.h"

namespace bedrock::sqlite3 {

// The syncs of one write-ahead log through any number of open files. Linux
// calls a page that it could not write clean, and does not tell a file that is
// opened after another was told (lib/errseq.c). If only the disk's flush
// failed, it tells no other file at all (ext4_sync_file in fs/ext4/fsync.c). So
// after one that has failed, an OK of the kernel would say nothing.
//
// One at a time: the caller has a lock for it.
class SqliteLogSyncs {
 public:
  // SQLite's code, of `sync`. Once one is not SQLITE_OK it is that of all later
  // ones, whose `sync` is not called.
  int Sync(absl::FunctionRef<int()> sync) {
    if (failure_ == SQLITE_OK) failure_ = sync();
    return failure_;
  }

 private:
  friend class SqliteLogSyncsProof;  // sqlite_proof/log_syncs_proof_test.cc

  int failure_ = SQLITE_OK;
};

}  // namespace bedrock::sqlite3

#endif  // BEDROCK_SQLITE_LOG_SYNCS_H_
