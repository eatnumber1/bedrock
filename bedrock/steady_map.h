// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_STEADY_MAP_H_
#define BEDROCK_STEADY_MAP_H_

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/container/flat_hash_map.h"
#include "absl/functional/function_ref.h"

namespace bedrock {

// An absl::flat_hash_map that grows a few entries at a time, for a thread that
// others wait for, or a lock. The insertion that finds a flat_hash_map full
// moves all of its entries: 137 to 157 ms at 3.7 million. This makes a new
// table, and each later change moves a few entries there.
//
// Two things still take longer with more entries: a table is allocated, with a
// byte to write for each place in it, and the old one is freed. That is 3 ms at
// 3.7 million.
template <typename Key, typename Value>
class SteadyMap {
 public:
  SteadyMap() = default;
  SteadyMap(const SteadyMap &) = delete;
  SteadyMap &operator=(const SteadyMap &) = delete;
  SteadyMap(SteadyMap &&) = delete;
  SteadyMap &operator=(SteadyMap &&) = delete;
  ~SteadyMap() = default;

  // How many keys there are.
  size_t size() const { return table_.size() + old_.size(); }

  // The value of `key`, or null. It may move with the next change.
  Value *absl_nullable Find(const Key &key) {
    if (auto found = table_.find(key); found != table_.end()) {
      return &found->second;
    }
    if (old_.empty()) return nullptr;
    auto found = old_.find(key);
    return found == old_.end() ? nullptr : &found->second;
  }
  const Value *absl_nullable Find(const Key &key) const {
    if (auto found = table_.find(key); found != table_.end()) {
      return &found->second;
    }
    if (old_.empty()) return nullptr;
    auto found = old_.find(key);
    return found == old_.end() ? nullptr : &found->second;
  }

  // Calls `visit` with each key and its value, in no order. This takes long
  // where there are many. `visit` must not change the map.
  void ForEach(
      absl::FunctionRef<void(const Key &, const Value &)> visit) const {
    for (const auto &[key, value] : table_) visit(key, value);
    for (const auto &[key, value] : old_) visit(key, value);
  }

  // The value of `key`, a Value() if it had none. It may move with the next
  // change. This function and Renew have loops in Abseil that a user's proof of
  // bounded work (tools/bounded) has to accept by the function's name, so
  // neither is ever part of its caller.
  ABSL_ATTRIBUTE_NOINLINE Value &operator[](const Key &key)
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    if (Value *found = Find(key)) return *found;
    MoveSome();
    if (room_ == 0) Renew();
    --room_;
    return table_[key];
  }

  // Takes `key` out. Its value, or none if there was none.
  std::optional<Value> Take(const Key &key) {
    MoveSome();
    if (auto found = table_.find(key); found != table_.end()) {
      std::optional<Value> value = std::move(found->second);
      table_.erase(found);
      return value;
    }
    if (old_.empty()) return std::nullopt;
    auto found = old_.find(key);
    if (found == old_.end()) return std::nullopt;
    if (found == next_) ++next_;
    std::optional<Value> value = std::move(found->second);
    old_.erase(found);
    return value;
  }

 private:
  using Table = absl::flat_hash_map<Key, Value>;

  // chosen: a table is empty long before the next one is full, and to move as
  // many takes well below a microsecond.
  static constexpr size_t kMovedAtOnce = 4;
  // chosen: one that Abseil has no smaller table for.
  static constexpr size_t kLeastRoom = 14;

  // Moves entries out of the old table.
  void MoveSome() {
    if (old_.capacity() == 0) return;
    for (size_t i = 0; i < kMovedAtOnce && !old_.empty(); ++i) {
      auto moved = next_++;
      table_.insert(old_.extract(moved));
    }
    if (old_.empty()) old_ = Table();
  }

  // Makes a table with room for all that there are and as many again.
  ABSL_ATTRIBUTE_NOINLINE void Renew() {
    // Not a move: with a sanitizer Abseil may hash all entries again then.
    old_.swap(table_);
    next_ = old_.begin();
    room_ = std::max(old_.size(), kLeastRoom);
    table_.reserve(old_.size() + room_);
  }

  Table table_;
  // How many more keys fit into table_, besides those of old_. A key that is
  // taken makes no room, because the table may have to be made anew all the
  // same.
  size_t room_ = 0;
  // What table_ was before. Empty once all are moved.
  Table old_;
  // The next to move. Of no use once old_ is empty.
  Table::iterator next_ = old_.end();
};

}  // namespace bedrock

#endif  // BEDROCK_STEADY_MAP_H_
