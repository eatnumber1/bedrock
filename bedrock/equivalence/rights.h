// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Who has a right that exists once, such as to free a block, on one way through
// a program. No program stores it: only the specification speaks of it.
#ifndef BEDROCK_EQUIVALENCE_RIGHTS_H_
#define BEDROCK_EQUIVALENCE_RIGHTS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/base/attributes.h"
#include "bedrock/equivalence/term.h"

namespace bedrock {

// The addresses, or other numbers, that one kind of right is had of.
class Rights {
 public:
  // None, of a right that the number `none` never has.
  explicit Rights(uint64_t none) : none_(none) {}
  // Any, as where a proof goes on from a place. Those that have to be used are
  // of addresses that Keep() is told of.
  static Rights Any(Terms &terms, uint64_t none);

  uint64_t none() const { return none_; }
  TermRef IsNone(Terms &terms, TermRef address) const;

  // Whether the right of `address` is had, a number of one bit.
  TermRef Has(Terms &terms, TermRef address) const;
  // From here on it is, or is not.
  // `by` says to people what gave it.
  void Give(TermRef address, TermRef is_had, std::string by);
  void Take(Terms &terms, TermRef address);
  // `address` may be one of those that were had at first.
  void Keep(TermRef address, std::string by);
  // All addresses that may have one, with what gave it. Some have none any
  // more.
  const std::vector<std::pair<TermRef, std::string>> &given() const
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return given_;
  }
  // Whether some may be had. It asks no solver, so at times there is none all
  // the same.
  bool MayHaveSome() const { return at_first_.has_value() || !given_.empty(); }

 private:
  uint64_t none_;
  // A memory that says it of each address, or nothing if there was none.
  std::optional<TermRef> at_first_ = {};
  // What has changed since, in order: an address, and whether it is had.
  std::vector<std::pair<TermRef, TermRef>> changes_ = {};
  // Without those that it was taken from by the same name.
  std::vector<std::pair<TermRef, std::string>> given_ = {};
};

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_RIGHTS_H_
