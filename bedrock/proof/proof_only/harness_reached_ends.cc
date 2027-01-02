// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Proofs that ask for their ends (reached_end.h), for reached_ends_test: some
// that come to both, and one for each way in which such a run is no proof.
#include <cstdint>

#include "bedrock/proof/crucible.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/proof/reached_end.h"

namespace bedrock {
namespace {

constexpr uint32_t kMost = 9;  // chosen: any above 0

uint32_t AnyValue() { return Any32UpTo("value", kMost); }

void CheckEnds(Ends &ends, uint32_t value) {
  ends.Check(value != 0, "vacuity-accept");
  ends.Check(value == 0, "vacuity-refuse");
}

void AssumeIn(bool where, bool condition) {
  if (where) CrucibleAssume(static_cast<uint8_t>(condition), __FILE__, 0);
}

PROOF(ReachedEnds, Both) {
  Ends ends;
  uint32_t value = AnyValue();
  ends.Check(value <= kMost, "bound");
  CheckEnds(ends, value);
  ends.Ask();
}

// Each of its cases comes to both, and is one of those that the goals are of.
PROOF(ReachedEnds, BothInEachCase) {
  Ends ends;
  constexpr int kCases = 3;  // chosen: any above 1
  for (int i = 0; i < kCases; ++i) CheckEnds(ends, AnyValue());
  ends.Check(AnyValue() <= kMost, "bound");
  ends.Ask();
}

PROOF(ReachedEnds, ContradictionBeforeAccept) {
  Ends ends;
  uint32_t value = AnyValue();
  AssumeIn(value == 0, /*condition=*/false);
  ends.Check(value <= kMost, "bound");
  CheckEnds(ends, value);
  ends.Ask();
}

PROOF(ReachedEnds, ContradictionBeforeRefuse) {
  Ends ends;
  uint32_t value = AnyValue();
  AssumeIn(value != 0, /*condition=*/false);
  ends.Check(value <= kMost, "bound");
  CheckEnds(ends, value);
  ends.Ask();
}

PROOF(ReachedEnds, FalseGoal) {
  Ends ends;
  uint32_t value = AnyValue();
  ends.Check(value < kMost, "bound");
  CheckEnds(ends, value);
  ends.Ask();
}

// What is false only of the values that came to an end before it.
PROOF(ReachedEnds, FalseGoalAfterItsEnd) {
  Ends ends;
  uint32_t value = AnyValue();
  CheckEnds(ends, value);
  ends.Check(value != 0, "bound");
  ends.Ask();
}

// The second is false only of the values that the first is false of: crux does
// not take a goal for true after it found one of them. So each goal is asked of
// all values that come to it, and a canary finds its own after another failed.
PROOF(ReachedEnds, FalseGoalAfterTheSame) {
  Ends ends;
  uint32_t value = AnyValue();
  CheckEnds(ends, value);
  ends.Check(value != 1, "bound");
  ends.Check(value != 1, "bound-again");
  ends.Ask();
}

PROOF(ReachedEnds, EndNotReached) {
  Ends ends;
  uint32_t value = AnyValue();
  ends.Check(value <= kMost, "bound");
  ends.Check(value != 0, "vacuity-accept");
  ends.Ask();
}

PROOF(ReachedEnds, MistypedEnd) {
  Ends ends;
  uint32_t value = AnyValue();
  ends.Check(value != 0, "vacuity-accept");
  ends.Check(value == 0, "vacuity-refused");
  ends.Ask();
}

// A goal of the harness's own that has the name of an end.
PROOF(ReachedEnds, EndTwice) {
  Ends ends;
  CheckEnds(ends, AnyValue());
  ends.Ask();
  CrucibleAssert(static_cast<uint8_t>(AnyValue() != 0), "vacuity-accept", 0);
}

}  // namespace
}  // namespace bedrock
