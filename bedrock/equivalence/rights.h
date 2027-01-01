// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Who has a right that exists once, such as to free a block, on one way through
// a program. No program stores it: only the specification speaks of it.
#ifndef BEDROCK_EQUIVALENCE_RIGHTS_H_
#define BEDROCK_EQUIVALENCE_RIGHTS_H_

#include <optional>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_set.h"
#include "bedrock/equivalence/term.h"

namespace bedrock {

// The addresses, or other numbers, that one kind of right is had of.
class Rights {
 public:
  // None.
  Rights() = default;
  // Any, as where a proof goes on from a place.
  static Rights Any(Terms &terms);

  // Whether the right of `address` is had, a number of one bit.
  TermRef Has(Terms &terms, TermRef address) const;
  // From here on it is, or is not.
  void Give(TermRef address, TermRef is_had);
  void Take(Terms &terms, TermRef address);
  // Whether some may be had. It asks no solver, so at times there is none all
  // the same.
  bool MayHaveSome() const { return at_first_.has_value() || !given_.empty(); }

 private:
  // A memory that says it of each address, or nothing if there was none.
  std::optional<TermRef> at_first_ = {};
  // What has changed since, in order: an address, and whether it is had.
  std::vector<std::pair<TermRef, TermRef>> changes_ = {};
  // The addresses that were given one and not taken it by the same name.
  absl::flat_hash_set<TermRef> given_ = {};
};

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_RIGHTS_H_
