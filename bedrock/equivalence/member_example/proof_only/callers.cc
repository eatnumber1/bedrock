// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Callers of the members of Tally, which are there by their guarantees alone.
#include <cstddef>
#include <utility>

#include "bedrock/equivalence/member_example/proof_only/tally.h"
#include "bedrock/proof/guaranteed.h"

template struct bedrock::StandInFor<&bedrock::Tally::Count>;
template struct bedrock::StandInFor<&bedrock::Tally::Add>;
template struct bedrock::StandInFor<&bedrock::Tally::Take>;

// The names that callers.txt has.
extern "C" {
bool AddedToItselfIsTwice(size_t count);
bool AnotherIsAddedAndStays(size_t count, size_t more);
bool WhatIsTakenIsGone(size_t count);
}

bool AddedToItselfIsTwice(size_t count) {
  bedrock::Tally tally(count);
  tally.Add(tally);
  return tally.Count() == 2 * count;
}

bool AnotherIsAddedAndStays(size_t count, size_t more) {
  bedrock::Tally tally(count);
  bedrock::Tally other(more);
  tally.Add(other);
  return tally.Count() == count + more && other.Count() == more;
}

bool WhatIsTakenIsGone(size_t count) {
  bedrock::Tally tally(count);
  size_t taken = std::move(tally).Take();
  // NOLINTNEXTLINE(bugprone-use-after-move): that is what Take leaves.
  return taken == count && tally.Count() == 0;
}
