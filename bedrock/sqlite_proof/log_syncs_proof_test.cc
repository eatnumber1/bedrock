// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// SqliteLogSyncs for every answer of the kernel: a sync is OK only if each
// write before it is on the disk.
//
// One sync, from every state that earlier writes and syncs can have left, which
// it leaves such a state. So any number of them, in any order.
//
// Not covered: other codes than two, as none is told from another; that the
// kernel's OK is true while nothing is lost; and that SQLite syncs the log by
// this alone (sqlite_one_program_test.cc).
#include <sqlite3.h>

#include "absl/base/nullability.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/sqlite_log_syncs.h"

namespace bedrock::sqlite3 {

class SqliteLogSyncsProof {
 public:
  static int &FailureOf(SqliteLogSyncs &syncs) { return syncs.failure_; }
};

namespace {

int AnyFailure(const void *absl_nonnull name) {
  return Either(name) ? SQLITE_IOERR_FSYNC : SQLITE_IOERR_DIR_FSYNC;
}

// Linux's cache of the log: what is written and not on the disk.
struct Kernel {
  int Sync() {
    bool fails = Either("the sync fails");
    // It may have failed before it came to the pages.
    if (fails && Either("still dirty")) return AnyFailure("code");
    lost = lost || (fails && dirty);
    dirty = false;
    return fails ? AnyFailure("code") : SQLITE_OK;
  }

  bool dirty;  // still to be written there
  bool lost;   // given up
};

PROVED_TEST(SqliteLogSyncsTest, OkMeansThatEachWriteBeforeItIsOnTheDisk) {
  SqliteLogSyncs syncs;
  bool failed = Either("an earlier sync failed");
  int earlier = failed ? AnyFailure("earlier") : SQLITE_OK;
  SqliteLogSyncsProof::FailureOf(syncs) = earlier;
  // Only a sync that failed can have left something that is given up.
  Kernel kernel = {.dirty = Either("dirty"), .lost = failed && Either("lost")};

  int code = syncs.Sync([&] { return kernel.Sync(); });

  EXPECT_TRUE(code != SQLITE_OK || (!kernel.dirty && !kernel.lost));
  EXPECT_TRUE(!failed || code == earlier);
  EXPECT_TRUE(!kernel.lost ||
              SqliteLogSyncsProof::FailureOf(syncs) != SQLITE_OK);
  SOMETIMES(code == SQLITE_OK);
  SOMETIMES(kernel.lost && !failed);
}

}  // namespace
}  // namespace bedrock::sqlite3
