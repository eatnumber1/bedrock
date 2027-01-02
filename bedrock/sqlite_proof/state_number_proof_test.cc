// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Proofs of what the number of a database's state says (sqlite_state_number.h),
// for any number of commits.
//
// The class is the one that runs. Its atomic is here, and so is the header of
// the log's index, by which a commit is seen: a store of a release, which a
// reader loads by an acquire (third_party/sqlite/README.md). A load gives the
// value of any store that release_acquire.h lets it see. Commits come one after
// another, for the writer holds a lock. Commit i makes the number 2i - 1, then
// writes the header of state i, then makes the number 2i.
#include <atomic>
#include <cstdint>

#include "bedrock/proof/proved_test.h"
#include "bedrock/sqlite_proof/proof_only/release_acquire.h"
#include "bedrock/sqlite_state_number.h"

namespace bedrock {
namespace {

// No round of a proof comes near the last number.
constexpr uint64_t kCommits = uint64_t{1} << 62;

struct Memory {
  bool reads = false;
  // False: C++ does not allow what the loads gave.
  bool possible = true;
  // Whether each load of a reader is an acquire, and each store a release.
  bool is_ordered = true;
  // The writer's: the number, and what it does in a commit, in its order.
  uint64_t number = 0;
  uint32_t clock = 0;
  uint32_t odd_at = 0;
  uint32_t shown_at = 0;
  uint32_t even_at = 0;
  uint32_t stores = 0;
  // The reader's: it has seen this step and all before it.
  Step seen = {};
};
Memory memory;

// Any store that the reader may see, of two to one place in each round.
uint64_t AnyRound() {
  uint64_t round = Any64("round");
  memory.possible = memory.possible && round < kCommits;
  return round;
}

void Sees(Step store, Step next) {
  memory.possible = memory.possible &&
                    MaySee(store, next, memory.seen, {.round = UINT64_MAX});
  See(memory.seen, store);
}

class NumberInMemory {
 public:
  explicit NumberInMemory(uint64_t) {}

  static uint64_t Load(std::memory_order order) {
    if (!memory.reads) return memory.number;
    memory.is_ordered = memory.is_ordered && order == std::memory_order_acquire;
    uint64_t round = AnyRound();
    bool is_even = Any32("even") % 2 == 0;
    // Before the first commit the number is 0.
    memory.possible = memory.possible && (round > 0 || is_even);
    Step odd = {.round = round, .place = memory.odd_at};
    Step even = {.round = round, .place = memory.even_at};
    Step next_odd = {.round = round + 1, .place = memory.odd_at};
    if (is_even) {
      Sees(even, next_odd);
      return 2 * round;
    }
    Sees(odd, even);
    return (2 * round) - 1;
  }

  static void Store(uint64_t value, std::memory_order order) {
    memory.is_ordered = memory.is_ordered && order == std::memory_order_release;
    memory.number = value;
    ++memory.stores;
    uint32_t now = ++memory.clock;
    if (value % 2 == 0) {
      memory.even_at = now;
    } else {
      memory.odd_at = now;
    }
  }

  // Of the numbers of one snapshot each.
  static uint64_t FetchAdd(uint64_t, std::memory_order) {
    return Any64("alone") | 1;
  }
};

using Number = sqlite3::StateNumberOf<NumberInMemory>;

// The writer's order, and then a reader that has seen any step.
Number AnyReader() {
  Number number;
  memory = {};
  number.BeforeShown();
  memory.shown_at = ++memory.clock;
  number.AfterShown();
  memory.reads = true;
  memory.seen = {.round = AnyRound(), .place = Any32("seen's place")};
  return number;
}

// The state of a new snapshot: that of the header that it sees.
uint64_t TakeSnapshot() {
  uint64_t state = AnyRound();
  Sees({.round = state, .place = memory.shown_at},
       {.round = state + 1, .place = memory.shown_at});
  return state;
}

PROVED_TEST(StateNumberProofTest, ACommitMakesItOddThenEven) {
  Number number;
  memory = {};
  uint64_t before = 2 * AnyRound();
  if (!memory.possible) return;
  memory.number = before;
  bool tells = Any32("tells") % 2 == 0;
  if (tells) {
    number.BeforeShown();
    number.BeforeShown();
    EXPECT_EQ(memory.number, before + 1);
  }
  number.AfterShown();
  EXPECT_EQ(memory.number, tells ? before + 2 : before);
  EXPECT_EQ(memory.stores, tells ? 2U : 0U);
  EXPECT_TRUE(memory.is_ordered);
  SOMETIMES(!tells);
}

// So two snapshots with the same even number show the same state.
PROVED_TEST(StateNumberProofTest, AnEvenNumberIsOfOneState) {
  Number number = AnyReader();
  uint64_t before = number.Now();
  uint64_t state = TakeSnapshot();
  uint64_t of_snapshot = number.OfSnapshot(before);
  if (!memory.possible || of_snapshot % 2 != 0) return;
  EXPECT_EQ(of_snapshot, 2 * state);
  EXPECT_TRUE(memory.is_ordered);
  SOMETIMES(state > UINT32_MAX);
}

// Of each commit that the reader knows of in whatever way: it was told of it
// after the Write(), or saw it in another snapshot.
PROVED_TEST(StateNumberProofTest, TheNewestIsNotOlderThanAnySeen) {
  Number number = AnyReader();
  uint64_t known = TakeSnapshot();
  uint64_t mine = Any64("mine");
  bool is_newest = number.IsNewest(mine);
  if (!memory.possible || !is_newest) return;
  EXPECT_EQ(mine % 2, 0U);
  EXPECT_TRUE(mine / 2 >= known);
  SOMETIMES(mine / 2 > known);
}

}  // namespace
}  // namespace bedrock
