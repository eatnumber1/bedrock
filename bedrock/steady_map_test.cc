// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/steady_map.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/random/random.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Eq;
using ::testing::Le;
using ::testing::SizeIs;

template <typename Number>
class SteadyMapOfTest : public testing::Test {};

// Abseil keeps one entry of up to 8 bytes in the map itself.
using Numbers = testing::Types<uint32_t, uint64_t>;
TYPED_TEST_SUITE(SteadyMapOfTest, Numbers);

// Makes each of the calls many times, in any order and with any key.
//
// No proof tried: crux would have to run the code of absl::flat_hash_map, with
// its vector instructions and a hash that mixes every bit of a key.
TYPED_TEST(SteadyMapOfTest, HoldsWhatAPlainMapHolds) {
  // chosen: enough for a table to be made anew while the one before still has
  // entries, and for each key to come many times.
  constexpr TypeParam kKeys = 300;
  constexpr TypeParam kCalls = 100'000;
  // How many calls the map mostly grows, and then mostly shrinks.
  constexpr TypeParam kOneWay = 1000;
  // Of this many calls one goes the other way.
  constexpr int kOneIn = 4;
  // chosen: a walk takes as long as many calls.
  constexpr TypeParam kWalkedEach = 97;
  // chosen: any number, but the same each time, so that a failure comes again.
  constexpr int kSeed = 20261228;
  absl::BitGen random(std::seed_seq{kSeed});
  SteadyMap<TypeParam, TypeParam> map;
  absl::btree_map<TypeParam, TypeParam> plain;
  for (TypeParam call = 1; call <= kCalls; ++call) {
    TypeParam key = absl::Uniform(random, TypeParam{0}, kKeys);
    bool grows = call / kOneWay % 2 == 0;
    if (absl::Uniform(random, 0, kOneIn) == 0 ? grows : !grows) {
      auto held = plain.extract(key);
      std::optional<TypeParam> taken = map.Take(key);
      ASSERT_THAT(taken.has_value(), Eq(!held.empty()));
      if (taken.has_value()) ASSERT_THAT(*taken, Eq(held.mapped()));
    } else {
      map[key] += call;
      plain[key] += call;
    }
    ASSERT_THAT(map.size(), Eq(plain.size()));
    TypeParam other = absl::Uniform(random, TypeParam{0}, kKeys);
    auto held = plain.find(other);
    const TypeParam *found = std::as_const(map).Find(other);
    ASSERT_THAT(found != nullptr, Eq(held != plain.end()));
    if (found != nullptr) ASSERT_THAT(*found, Eq(held->second));
    if (call % kWalkedEach != 0) continue;
    std::vector<std::pair<TypeParam, TypeParam>> walked;
    map.ForEach([&walked](TypeParam at, TypeParam value) {
      walked.emplace_back(at, value);
    });
    ASSERT_THAT(walked, SizeIs(plain.size()));
    absl::btree_map<TypeParam, TypeParam> walked_map(walked.begin(),
                                                     walked.end());
    ASSERT_THAT(walked_map, Eq(plain));
  }
}

// A key that counts how often it is hashed, which each move to another table
// needs.
struct CountedKey {
  uint64_t number = 0;
  size_t *absl_nonnull hashes;

  friend bool operator==(const CountedKey &a, const CountedKey &b) {
    return a.number == b.number;
  }
  template <typename H>
  friend H AbslHashValue(H state, const CountedKey &key) {
    ++*key.hashes;
    return H::combine(std::move(state), key.number);
  }
};

// No proof tried, as above. An absl::flat_hash_map hashes all that it has when
// it grows.
TEST(SteadyMapTest, NoInsertionMovesMany) {
  // chosen: the table is made anew more than ten times.
  constexpr uint64_t kKeys = 100'000;
  // chosen: far below the thousands that the larger tables have.
  constexpr size_t kFew = 32;
  size_t hashes = 0;
  size_t most = 0;
  SteadyMap<CountedKey, uint64_t> map;
  for (uint64_t number = 0; number < kKeys; ++number) {
    hashes = 0;
    map[{.number = number, .hashes = &hashes}] = number;
    most = std::max(most, hashes);
  }
  EXPECT_THAT(map.size(), Eq(kKeys));
  EXPECT_THAT(most, Le(kFew));
}

}  // namespace
}  // namespace bedrock
