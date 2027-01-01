// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Proofs of how our SQLite reads and writes the header of the log's index
// (third_party/sqlite/README.md), for any number of writers at once.
//
// The functions are SQLite's own. Their loads, stores and barrier are here. A
// store notes its place in the order of a write. A load gives the word of any
// write that release_acquire.h lets it see. Writes are in one order, for the
// writer holds a lock.
#include <array>
#include <cstddef>
#include <cstdint>

#include "absl/base/nullability.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/sqlite_proof/proof_only/release_acquire.h"

namespace bedrock {
namespace {

// NOLINTBEGIN(readability-identifier-naming): SQLite's file has these names
using u32 = uint32_t;
using u64 = uint64_t;
// NOLINTEND(readability-identifier-naming)
struct Wal {};

constexpr size_t kWords = 6;
constexpr size_t kBothCopies = 2 * kWords;
constexpr int kHalf = 32;

struct Memory {
  // What a write does, in its order.
  u32 clock = 0;
  std::array<u32, kBothCopies> stored_at = {};
  std::array<u64, kBothCopies> stored = {};
  u32 barrier_at = 0;

  // The reader. It sees `seen` and all before it.
  bool reads = false;
  bool possible = false;  // false: C++ does not allow what the loads gave
  bool after_barrier = false;
  Step seen = {};        // its rounds are the writes
  u64 last_barrier = 0;  // the last write whose barrier is before the reader's
  std::array<u64, kBothCopies> loaded = {};  // the write that each load saw
  // The words of up to two writes, by the one that was first asked for.
  std::array<bool, kWords> known = {};
  std::array<u64, kWords> known_write = {};
  std::array<u64, kWords> known_word = {};
};
Memory memory;
std::array<volatile u64, kBothCopies> shared;

size_t PlaceOf(const volatile u64 *absl_nonnull place) {
  return static_cast<size_t>(place - shared.data());
}

// Word i of write `write`: its number in the first two, and anything else.
u64 WordOf(size_t i, u64 write) {
  if (i == 0) return (write >> kHalf << kHalf) | 1;
  u64 any = Any64("word");
  if (memory.known[i]) {
    any = memory.known_write[i] == write ? memory.known_word[i] : any;
  } else {
    memory.known[i] = true;
    memory.known_write[i] = write;
    memory.known_word[i] = any;
  }
  if (i == 1) return (any >> kHalf << kHalf) | (write & UINT32_MAX);
  return any;
}

void Store(volatile u64 *absl_nonnull place, u64 value) {
  memory.stored_at[PlaceOf(place)] = ++memory.clock;
  memory.stored[PlaceOf(place)] = value;
}

u64 Load(const volatile u64 *absl_nonnull place) {
  size_t i = PlaceOf(place);
  u32 at = memory.stored_at[i];
  u64 write = Any64("write");
  Step store = {.round = write, .place = at};
  Step next = {.round = write + 1, .place = at};
  // The writes whose barrier is after the reader's happen after what the reader
  // did before its own.
  Step end = {.round = memory.last_barrier + 1, .place = memory.barrier_at};
  if (memory.after_barrier) end = {.round = UINT64_MAX};
  memory.possible = memory.possible && MaySee(store, next, memory.seen, end);
  See(memory.seen, store);
  memory.loaded[i] = write;
  return WordOf(i % kWords, write);
}

void Barrier(Wal *absl_nonnull) {
  if (!memory.reads) {
    memory.barrier_at = ++memory.clock;
    return;
  }
  memory.after_barrier = true;
  See(memory.seen, {.round = memory.last_barrier, .place = memory.barrier_at});
}

// Its walHdrLoad, walHdrStore and walShmBarrier are the three above
// (:wal_header_stand_ins).
#include "sqlite3_wal_header.h"

// The order of a write, and a reader that has seen all of write `whole`.
Wal BeginRead(u64 whole) {
  Wal wal;
  memory = {};
  std::array<u64, kWords> words = {};
  walHdrWrite(&wal, shared.data(), words.data());
  memory.reads = true;
  memory.possible = true;
  memory.seen = {.round = whole, .place = memory.clock};
  memory.last_barrier = Any64("last barrier");
  memory.possible = whole >= 1 && whole <= memory.last_barrier &&
                    memory.last_barrier < UINT64_MAX;
  return wal;
}

PROOF(WalHeaderProofTest, BothCopiesGetEveryWord) {
  Wal wal;
  memory = {};
  std::array<u64, kWords> words = {};
  for (u64 &word : words) word = Any64("word");
  walHdrWrite(&wal, shared.data(), words.data());
  bool same = true;
  for (size_t i = 0; i < kBothCopies; ++i) {
    same = same && memory.stored[i] == words[i % kWords];
  }
  EXPECT_TRUE(same);
  SOMETIMES(words[0] != words[1]);
}

PROOF(WalHeaderProofTest, EachWriteHasTheNextNumber) {
  u64 before = Any64("number");
  u32 high = static_cast<u32>(before >> kHalf);
  u32 low = static_cast<u32>(before);
  walHdrCount(&high, &low);
  u64 after = (u64{high} << kHalf) | low;
  EXPECT_EQ(after, before + 1);
  SOMETIMES(low == 0);
}

// What is read is one write: not older than one that had ended before, and not
// newer than the last one whose barrier is before the reader's.
PROOF(WalHeaderProofTest, WhatIsReadIsOneWrite) {
  u64 whole = Any64("whole");
  Wal wal = BeginRead(whole);
  std::array<u64, kWords> words = {};
  int differ = walHdrRead(&wal, shared.data(), words.data());
  if (!memory.possible || differ != 0) return;
  u64 write = memory.loaded[1];
  bool one = words[0] == WordOf(0, write);
  for (size_t i = 2; i < kWords; ++i) one = one && memory.loaded[i] == write;
  EXPECT_TRUE(one);
  EXPECT_TRUE(whole <= write && write <= memory.last_barrier);
  SOMETIMES(whole < write);
}

// A header that is found unchanged is that of the last write whose barrier is
// before the reader's.
PROOF(WalHeaderProofTest, UnchangedIsTheLastWrite) {
  Wal wal = BeginRead(Any64("whole"));
  Barrier(&wal);
  u64 mine = Any64("mine");
  if (mine > memory.last_barrier) return;
  std::array<u64, kWords> words = {};
  for (size_t i = 0; i < kWords; ++i) words[i] = WordOf(i, mine);
  int differ = walHdrDiffers(shared.data(), words.data());
  if (!memory.possible || differ != 0) return;
  EXPECT_EQ(mine, memory.last_barrier);
  SOMETIMES(mine > UINT32_MAX);
}

}  // namespace
}  // namespace bedrock
