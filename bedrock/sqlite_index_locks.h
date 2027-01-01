// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_SQLITE_INDEX_LOCKS_H_
#define BEDROCK_SQLITE_INDEX_LOCKS_H_

#include <sqlite3.h>

#include <atomic>
#include <cstdint>

namespace bedrock::sqlite3 {

// The locks that SQLite's xShmLock asks for on the index of a write-ahead log
// (https://sqlite.org/walformat.html, "WAL Locks"), for a database that only
// this program has open: all eight are in one word, which its connections
// share. Each call that changes a lock, and each Barrier, is a
// read-modify-write of that word. So they are in one order, and each sees what
// was written before those ahead of it.
//
// Thread-safe, if each Held is used by one thread at a time.
class SqliteIndexLocks {
 public:
  // That can share one lock: what the seven bits below kWriter count to. The
  // next is SQLITE_BUSY.
  static constexpr int kMostThatShare = 127;

  // What one connection has: its part of the word.
  class Held {
   public:
    Held() = default;

   private:
    friend class SqliteIndexLocks;
    friend class SqliteIndexLocksProof;
    uint64_t part_ = 0;
  };

  SqliteIndexLocks() = default;
  SqliteIndexLocks(const SqliteIndexLocks &) = delete;
  SqliteIndexLocks &operator=(const SqliteIndexLocks &) = delete;
  SqliteIndexLocks(SqliteIndexLocks &&) = delete;
  SqliteIndexLocks &operator=(SqliteIndexLocks &&) = delete;
  ~SqliteIndexLocks() = default;

  // xShmLock: SQLITE_OK, or SQLITE_BUSY and nothing is changed. To unlock is
  // always SQLITE_OK, also what `held` does not have.
  int Lock(Held &held, int first, int count, int flags) {
    uint64_t locks = BytesOf(first, count);
    if ((flags & SQLITE_SHM_UNLOCK) != 0) {
      GiveBack(held, locks);
      return SQLITE_OK;
    }
    return Take(held, locks, (flags & SQLITE_SHM_SHARED) != 0);
  }

  // xShmBarrier.
  void Barrier() { word_.fetch_add(0, std::memory_order_seq_cst); }

  // For a connection that is closed.
  void UnlockAll(Held &held) { GiveBack(held, ~uint64_t{0}); }

 private:
  friend class SqliteIndexLocksProof;  // sqlite_proof/index_locks_proof_test.cc

  // Each lock is a byte: how many share it, or kWriter alone. This is one that
  // shares, for each of the eight.
  static constexpr uint64_t kOne = 0x0101010101010101;
  // The top bit of each byte, which the count never reaches.
  static constexpr uint64_t kWriter = 0x8080808080808080;

  // All bits of the bytes of `count` locks.
  static uint64_t BytesOf(int first, int count) {
    // Of a byte: the word has 64 for the eight locks (SQLITE_SHM_NLOCK).
    constexpr int kBits = 64 / SQLITE_SHM_NLOCK;
    return ~uint64_t{0} >> (kBits * (SQLITE_SHM_NLOCK - count))
                               << (kBits * first);
  }

  int Take(Held &held, uint64_t locks, bool shared) {
    uint64_t own = held.part_ & locks;
    uint64_t wanted = (shared ? kOne : kWriter) & locks;
    uint64_t seen = word_.load(std::memory_order_relaxed);
    uint64_t next = 0;
    do {
      uint64_t others = seen - own;
      next = others + wanted;
      // Shared, the writer's bit is set if there is a writer, or if the count
      // has no room for one more.
      uint64_t in_the_way = shared ? next & kWriter : others;
      if ((in_the_way & locks) != 0) return SQLITE_BUSY;
    } while (!word_.compare_exchange_weak(seen, next, std::memory_order_acq_rel,
                                          std::memory_order_relaxed));
    held.part_ = held.part_ - own + wanted;
    return SQLITE_OK;
  }

  void GiveBack(Held &held, uint64_t locks) {
    uint64_t own = held.part_ & locks;
    if (own == 0) return;
    held.part_ -= own;
    word_.fetch_sub(own, std::memory_order_acq_rel);
  }

  std::atomic<uint64_t> word_ = 0;
};

}  // namespace bedrock::sqlite3

#endif  // BEDROCK_SQLITE_INDEX_LOCKS_H_
