// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/sqlite_index_locks.h"

#include <sqlite3.h>

#include <array>
#include <functional>
#include <thread>

#include "gtest/gtest.h"

namespace bedrock::sqlite3 {
namespace {

constexpr int kRounds = 100000;

struct Guarded {
  SqliteIndexLocks locks;
  int count = 0;  // under lock 0
};

// Counts under the lock, and in `own` how often.
void Count(Guarded &guarded, int &own) {
  SqliteIndexLocks::Held held;
  for (int i = 0; i < kRounds; ++i) {
    int code =
        guarded.locks.Lock(held, 0, 1, SQLITE_SHM_LOCK | SQLITE_SHM_EXCLUSIVE);
    // The other one has it. That is no reason to wait.
    if (code != SQLITE_OK) continue;
    ++guarded.count;
    ++own;
    guarded.locks.UnlockAll(held);
  }
}

// With --config=tsan this says that whoever gets a lock sees what was written
// under it before.
//
// No proof: tried crux-llvm, which runs one thread, and takes each atomic
// operation for the strongest whatever its order is. It proves the rest
// (sqlite_proof/index_locks_proof_test.cc).
TEST(SqliteIndexLocksTest, LockShowsWhatTheLastHolderWrote) {
  Guarded guarded;
  std::array<int, 2> done = {};
  std::thread first(Count, std::ref(guarded), std::ref(done[0]));
  std::thread second(Count, std::ref(guarded), std::ref(done[1]));
  first.join();
  second.join();
  EXPECT_EQ(guarded.count, done[0] + done[1]);
  EXPECT_GT(guarded.count, 0);
}

}  // namespace
}  // namespace bedrock::sqlite3
