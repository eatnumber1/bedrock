// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which store a load may see, in C++20, where every load is an acquire, every
// store a release, and each place has one writer at a time.

// It is as strict as C++ for such code: it allows neither more nor less. For a
// relaxed load it would allow too little, as a later store that the load sees
// need not happen before it then. release_acquire_test.cc compares it with
// published verdicts.

// The text is that of the C++20 draft N4861 of 2020-04-03,
// timsong-cpp.github.io/cppwp/n4861/intro.races and /atomics.order.
#ifndef BEDROCK_SQLITE_PROOF_PROOF_ONLY_RELEASE_ACQUIRE_H_
#define BEDROCK_SQLITE_PROOF_PROOF_ONLY_RELEASE_ACQUIRE_H_

#include <cstdint>

namespace bedrock {

// A place in the order of what writers do one after another: one thread, or
// those that a lock lets in one at a time. What they do comes in rounds.
struct Step {
  uint64_t round = 0;
  uint32_t place = 0;

  // Written out: LLVM counts the branches of a default one wrong.
  friend constexpr bool operator<(const Step &left, const Step &right) {
    if (left.round != right.round) return left.round < right.round;
    return left.place < right.place;
  }
};

// Whether a load may see the store at `store`. `next` is the next one to the
// same place. The reader has `seen` its step and all before it: they happen
// before the load. What is at `end` or later happens after the load.
constexpr bool MaySee(Step store, Step next, Step seen, Step end) {
  // [intro.races]/14: "the value stored by some side effect A that modifies M,
  // where B does not happen before A".
  bool made = store < end;
  // /18: "If a side effect X on an atomic object M happens before a value
  // computation B of M, then the evaluation B shall take its value from X or
  // from a side effect Y that follows X in the modification order of M." /16
  // says the same of what an earlier load saw, which here is `seen` as well.
  bool newest_seen_or_later = seen < next;
  return made && newest_seen_or_later;
}

// The reader has seen the writers' step `what`, and so all before it.

// After a load that saw the store at `what`: [atomics.order]/2, "An atomic
// operation A that performs a release operation on an atomic object M
// synchronizes with an atomic operation B that performs an acquire operation on
// M and takes its value from any side effect in the release sequence headed by
// A", and what synchronizes happens before, with all that happens before it
// ([intro.races]/9 and /10).

// After a barrier that comes after the writers' barrier at `what`. A barrier is
// a read-modify-write of one word for all, or that word's mutex. /10 of
// [atomics.order]: it "shall always read the last value (in the modification
// order) written before the write associated with the read-modify-write
// operation". So all barriers are in one order, each in the release sequence of
// those before it ([intro.races]/5), and sees what they had seen.
constexpr void See(Step &seen, Step what) {
  if (seen < what) seen = what;
}

}  // namespace bedrock

#endif  // BEDROCK_SQLITE_PROOF_PROOF_ONLY_RELEASE_ACQUIRE_H_
