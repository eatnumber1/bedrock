// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_SHARDED_H_
#define BEDROCK_SHARDED_H_

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

#include "absl/base/attributes.h"
#include "absl/base/optimization.h"
#include "absl/base/thread_annotations.h"
#include "absl/synchronization/mutex.h"

namespace bedrock {

// A table in parts, each a T with a lock of its own, so that threads wait for
// each other only when they use the same part:
//
//   Sharded<absl::flat_hash_map<uint64_t, Node>> nodes;
//   auto &shard = nodes.Of(id);
//   absl::MutexLock lock(shard.mutex);
//   shard.value.erase(id);
//
// Nothing locks the whole of it, so what is done to several keys is not one
// step for other threads.
template <typename T>
class Sharded {
 public:
  // chosen: many more than the threads that use a table at one moment, so that
  // two of them seldom want one part.
  static constexpr size_t kShards = 64;

  // On cache lines of its own, or a lock taken here would slow down the CPUs
  // that use its neighbours.
  struct alignas(ABSL_CACHELINE_SIZE) Shard {
    mutable absl::Mutex mutex;
    T value ABSL_GUARDED_BY(mutex) = {};
  };

  Sharded() = default;
  Sharded(const Sharded &) = delete;
  Sharded &operator=(const Sharded &) = delete;
  Sharded(Sharded &&) = delete;
  Sharded &operator=(Sharded &&) = delete;
  ~Sharded() = default;

  // The one of `key`. Keys with a pattern, such as addresses or numbers that
  // count up, are spread over all of them.
  Shard &Of(uint64_t key) ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return shards_.at(IndexOf(key));
  }
  const Shard &Of(uint64_t key) const ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return shards_.at(IndexOf(key));
  }

  // The one at `index`, modulo kShards, for a caller that has its own way to
  // spread them, such as by CPU.
  Shard &At(size_t index) ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return shards_.at(index % kShards);
  }
  const Shard &At(size_t index) const ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return shards_.at(index % kShards);
  }

 private:
  static size_t IndexOf(uint64_t key) {
    // 2^64 divided by the golden ratio: the high bits of the product then
    // depend on every bit of the key (Knuth, The Art of Computer Programming,
    // volume 3, section 6.4).
    constexpr uint64_t kMultiplier = 0x9E3779B97F4A7C15;
    constexpr int kUnused = std::countl_zero(uint64_t{kShards - 1});
    return static_cast<size_t>((key * kMultiplier) >> kUnused);
  }

  std::array<Shard, kShards> shards_;
};

}  // namespace bedrock

#endif  // BEDROCK_SHARDED_H_
