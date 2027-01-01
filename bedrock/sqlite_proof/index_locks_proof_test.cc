// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// SqliteIndexLocks, for a connection beside any number of others, in every
// state that the word can have.
//
// crux runs one thread. That is enough: a call changes the word once, by an
// atomic operation whose result depends on the word alone that it replaces. So
// the others can only choose which word that is, and here it is any.
//
// Not covered: what the order of those operations makes visible
// (sqlite_index_locks_test.cc); and which locks SQLite asks for.
#include <sqlite3.h>

#include <atomic>
#include <cstdint>

#include "bedrock/proof/proved_test.h"
#include "bedrock/sqlite_index_locks.h"

namespace bedrock::sqlite3 {

class SqliteIndexLocksProof {
 public:
  static uint64_t &PartOf(SqliteIndexLocks::Held &held) { return held.part_; }
  static std::atomic<uint64_t> &WordOf(SqliteIndexLocks &locks) {
    return locks.word_;
  }
};

namespace {

using Proof = SqliteIndexLocksProof;

constexpr unsigned kBits = 8;
constexpr uint64_t kWriter = 0x80;
// As many as can share a lock. One more would look like a writer.
constexpr uint64_t kFull = SqliteIndexLocks::kMostThatShare;

uint64_t ByteOf(uint64_t word, unsigned lock) {
  return (word >> (kBits * lock)) & UINT8_MAX;
}

// What the connections with `one` and those with `other` have may be together:
// no lock has a writer beside anybody else, or more than 127 that share it.
bool MayBeTogether(uint64_t one, uint64_t other) {
  bool may = true;
  for (unsigned lock = 0; lock < SQLITE_SHM_NLOCK; ++lock) {
    uint64_t a = ByteOf(one, lock);
    uint64_t b = ByteOf(other, lock);
    may &= a <= kWriter && b <= kWriter;
    may &= a == 0 || b == 0 || a + b < kWriter;
  }
  return may;
}

// One connection shares a lock once.
bool IsOfOne(uint64_t part) {
  bool is = true;
  for (unsigned lock = 0; lock < SQLITE_SHM_NLOCK; ++lock) {
    uint64_t byte = ByteOf(part, lock);
    is &= byte <= 1 || byte == kWriter;
  }
  return is;
}

struct Request {
  unsigned first;
  unsigned count;
  bool shared;
  bool Has(unsigned lock) const {
    return lock >= first && lock - first < count;
  }
  int Flags(int what) const {
    return what | (shared ? SQLITE_SHM_SHARED : SQLITE_SHM_EXCLUSIVE);
  }
};

Request AnyRequest() {
  return {.first = Any32UpTo("first", SQLITE_SHM_NLOCK - 1),
          .count = 1 + Any32UpTo("count", SQLITE_SHM_NLOCK - 1),
          .shared = Either("shared")};
}

// What `one` has of the locks of `request` is `wanted`, and the rest is as in
// `before`.
bool IsChangedTo(uint64_t one, uint64_t before, const Request &request,
                 uint64_t wanted) {
  bool is = true;
  for (unsigned lock = 0; lock < SQLITE_SHM_NLOCK; ++lock) {
    is &= ByteOf(one, lock) ==
          (request.Has(lock) ? wanted : ByteOf(before, lock));
  }
  return is;
}

// Whether `others` keep this one from what it asks for.
bool IsInTheWay(uint64_t others, const Request &request) {
  bool is = false;
  for (unsigned lock = 0; lock < SQLITE_SHM_NLOCK; ++lock) {
    uint64_t byte = ByteOf(others, lock);
    is |= request.Has(lock) && (byte >= (request.shared ? kFull : 1));
  }
  return is;
}

// This connection has `own`, and the others together have `others`.
struct State {
  State()
      : own(Any64("own")),
        others(Any64("others")),
        possible(IsOfOne(own) && MayBeTogether(own, others)) {
    Proof::PartOf(held) = own;
    Proof::WordOf(locks) = own + others;
  }
  uint64_t Now() { return Proof::PartOf(held); }
  // Nobody else's count is lost, and the next call finds such a state again.
  bool IsKept() {
    return Proof::WordOf(locks) == Now() + others && IsOfOne(Now()) &&
           MayBeTogether(Now(), others);
  }

  uint64_t own;
  uint64_t others;
  bool possible;
  SqliteIndexLocks locks;
  SqliteIndexLocks::Held held;
};

PROVED_TEST(SqliteIndexLocksTest, LockTakesWhatIsAskedOrNothing) {
  State state;
  Request request = AnyRequest();
  if (!state.possible || request.first + request.count > SQLITE_SHM_NLOCK) {
    return;
  }

  int code = state.locks.Lock(state.held, static_cast<int>(request.first),
                              static_cast<int>(request.count),
                              request.Flags(SQLITE_SHM_LOCK));

  bool in_the_way = IsInTheWay(state.others, request);
  EXPECT_EQ(code, in_the_way ? SQLITE_BUSY : SQLITE_OK);
  uint64_t wanted = request.shared ? 1 : kWriter;
  bool is_taken = IsChangedTo(state.Now(), state.own, request, wanted);
  EXPECT_TRUE(in_the_way ? state.Now() == state.own : is_taken);
  EXPECT_TRUE(state.IsKept());
  SOMETIMES(in_the_way && request.shared);
  SOMETIMES(!in_the_way && request.shared && state.others != 0);
  SOMETIMES(!in_the_way && !request.shared);
}

// SQLite drops the error of an unlock, so one that fails would be a lock that
// nobody can have again.
PROVED_TEST(SqliteIndexLocksTest, UnlockNeverFails) {
  State state;
  Request request = AnyRequest();
  if (!state.possible || request.first + request.count > SQLITE_SHM_NLOCK) {
    return;
  }

  int code = state.locks.Lock(state.held, static_cast<int>(request.first),
                              static_cast<int>(request.count),
                              request.Flags(SQLITE_SHM_UNLOCK));

  EXPECT_EQ(code, SQLITE_OK);
  EXPECT_TRUE(IsChangedTo(state.Now(), state.own, request, 0));
  EXPECT_TRUE(state.IsKept());
  // By LockTakesWhatIsAskedOrNothing it can now be had again, unless one of the
  // others is in the way.
  SOMETIMES(state.Now() != state.own);
  SOMETIMES(state.Now() == state.own);
}

PROVED_TEST(SqliteIndexLocksTest, UnlockAllLeavesWhatTheOthersHave) {
  State state;
  if (!state.possible) return;
  state.locks.UnlockAll(state.held);
  EXPECT_EQ(state.Now(), 0);
  EXPECT_TRUE(state.IsKept());
  SOMETIMES(state.own != 0 && state.others != 0);
}

PROVED_TEST(SqliteIndexLocksTest, BarrierChangesNoLock) {
  State state;
  if (!state.possible) return;
  state.locks.Barrier();
  EXPECT_EQ(state.Now(), state.own);
  EXPECT_TRUE(state.IsKept());
  SOMETIMES(state.own != 0 && state.others != 0);
}

}  // namespace
}  // namespace bedrock::sqlite3
