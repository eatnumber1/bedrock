// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/sharded.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

#include "absl/base/optimization.h"
#include "absl/container/flat_hash_set.h"
#include "absl/synchronization/mutex.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::AllOf;
using ::testing::Each;
using ::testing::Eq;
using ::testing::Ge;
using ::testing::Le;

using Numbers = Sharded<absl::flat_hash_set<uint64_t>>;

// No two of them share a cache line.
static_assert(alignof(Numbers::Shard) >= ABSL_CACHELINE_SIZE);

// Adds `count` keys that are `step` apart.
void AddKeys(Numbers &numbers, uint64_t first, uint64_t count, uint64_t step) {
  for (uint64_t i = 0; i < count; ++i) {
    uint64_t key = first + (i * step);
    Numbers::Shard &shard = numbers.Of(key);
    absl::MutexLock lock(shard.mutex);
    shard.value.insert(key);
  }
}

// How many keys each part has.
std::vector<size_t> Sizes(const Numbers &numbers) {
  std::vector<size_t> sizes;
  sizes.reserve(Numbers::kShards);
  for (size_t i = 0; i < Numbers::kShards; ++i) {
    const Numbers::Shard &shard = numbers.At(i);
    absl::MutexLock lock(shard.mutex);
    sizes.push_back(shard.value.size());
  }
  return sizes;
}

// Whether the part of `key` has it.
bool Has(const Numbers &numbers, uint64_t key) {
  const Numbers::Shard &shard = numbers.Of(key);
  absl::MutexLock lock(shard.mutex);
  return shard.value.contains(key);
}

// chosen: enough that a part without any would be no accident.
constexpr uint64_t kOfEach = 16;
constexpr uint64_t kKeys = kOfEach * Numbers::kShards;

TEST(ShardedTest, SpreadsKeysThatCountUp) {
  Numbers numbers;
  AddKeys(numbers, 1, kKeys, 1);
  EXPECT_THAT(Sizes(numbers), Each(AllOf(Ge(kOfEach / 2), Le(kOfEach * 2))));
}

TEST(ShardedTest, SpreadsAddresses) {
  // chosen: what malloc and a page allocator give, as steps.
  constexpr std::array<uint64_t, 3> kSteps = {16, 64, 4096};
  constexpr uint64_t kFirst = uint64_t{1} << 46;
  for (uint64_t step : kSteps) {
    Numbers numbers;
    AddKeys(numbers, kFirst, kKeys, step);
    EXPECT_THAT(Sizes(numbers), Each(AllOf(Ge(kOfEach / 2), Le(kOfEach * 2))))
        << step;
  }
}

TEST(ShardedTest, AKeyIsWhereItWasPut) {
  Numbers numbers;
  AddKeys(numbers, 0, kKeys, 1);
  for (uint64_t key = 0; key < kKeys; ++key) {
    EXPECT_TRUE(Has(numbers, key)) << key;
  }
  EXPECT_FALSE(Has(numbers, kKeys));
}

TEST(ShardedTest, AnIndexPastTheEndStartsAgain) {
  Numbers numbers;
  EXPECT_THAT(&numbers.At(Numbers::kShards + 1), Eq(&numbers.At(1)));
}

// The thread sanitizer sees a part without its lock.
TEST(ShardedTest, ThreadsUseItAtOnce) {
  constexpr uint64_t kThreads = 4;
  Numbers numbers;
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (uint64_t first = 0; first < kThreads; ++first) {
    threads.emplace_back([&numbers, first] {
      AddKeys(numbers, first, kKeys / kThreads, kThreads);
    });
  }
  for (std::thread &thread : threads) thread.join();
  size_t all = 0;
  for (size_t size : Sizes(numbers)) all += size;
  EXPECT_THAT(all, Eq(kKeys));
}

}  // namespace
}  // namespace bedrock
