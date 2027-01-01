// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What release_acquire.h says for any steps, and not only for those that the
// litmus tests of release_acquire_test.cc have.
#include "bedrock/proof/proved_test.h"
#include "bedrock/sqlite_proof/proof_only/release_acquire.h"

namespace bedrock {
namespace {

// A thread that sees more may not go back to what it could not see before.
PROVED_TEST(SeeingMoreTest, AllowsNoMore) {
  Step store = {.round = Any64("store"), .place = Any32("store's place")};
  Step next = {.round = Any64("next"), .place = Any32("next's place")};
  Step end = {.round = Any64("end"), .place = Any32("end's place")};
  Step seen = {.round = Any64("seen"), .place = Any32("seen's place")};
  Step what = {.round = Any64("what"), .place = Any32("what's place")};
  Step more = seen;
  See(more, what);
  bool may = MaySee(store, next, seen, end);
  bool still_may = MaySee(store, next, more, end);
  bool is_hidden = may && !still_may;
  SOMETIMES(is_hidden);
  bool is_back = !may && still_may;
  EXPECT_FALSE(is_back);
}

}  // namespace
}  // namespace bedrock
