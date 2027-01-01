// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_EQUIVALENCE_MEMBER_EXAMPLE_PROOF_ONLY_TALLY_H_
#define BEDROCK_EQUIVALENCE_MEMBER_EXAMPLE_PROOF_ONLY_TALLY_H_

#include <array>
#include <cstddef>

#include "bedrock/guarantee.h"

namespace bedrock {

// One member of each kind that can have a guarantee.
class Tally {
 public:
  explicit Tally(size_t count) : count_(count) {}

  size_t Count() const noexcept;
  // `other` may be this one.
  void Add(const Tally &other);
  // What it had, and leaves 0.
  size_t Take() &&;

 private:
  template <auto>
  friend struct Guarantee;

  size_t count_;
  size_t adds_ = 0;
};

template <>
struct Guarantee<&Tally::Count> {
  static bool Allows(const Tally &self, size_t answer) {
    return answer == self.count_;
  }
};

template <>
struct Guarantee<&Tally::Add> {
  static std::array<Bytes, 1> Changes(Tally &self, const Tally & /*other*/) {
    return {{{.first = &self.count_, .size = sizeof(self.count_)}}};
  }
  static size_t Before(const Tally &self, const Tally &other) {
    return self.count_ + other.count_;
  }
  static bool Allows(const Tally &self, const Tally & /*other*/, size_t sum) {
    return self.count_ == sum;
  }
};

template <>
struct Guarantee<&Tally::Take> {
  static std::array<Bytes, 1> Changes(Tally &self) {
    return {{{.first = &self.count_, .size = sizeof(self.count_)}}};
  }
  static size_t Before(const Tally &self) { return self.count_; }
  static bool Allows(const Tally &self, size_t answer, size_t count) {
    return answer == count && self.count_ == 0;
  }
};

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_MEMBER_EXAMPLE_PROOF_ONLY_TALLY_H_
