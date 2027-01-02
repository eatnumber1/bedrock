// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What an instruction stores in a member of a struct, for stores.h.
#ifndef BEDROCK_EQUIVALENCE_MEMBER_CHANGES_H_
#define BEDROCK_EQUIVALENCE_MEMBER_CHANGES_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "bedrock/equivalence/ir.h"

namespace bedrock {

struct MemberChange {
  std::string where;  // the function that the instruction is in
  // "store", "atomic", "clear", "copy", or of assembly its text and what it is
  // given: a number, & and how far an address is in the member, or ?.
  std::string how;
  // Which 8 bytes of the member, counted in bytes. None: it may be any.
  std::optional<uint64_t> at = {};
  // Of the bits of those 8 bytes, or of any 8 of the member. What is in none of
  // these is not written. A "clear" may reach only some of them.
  uint64_t zeros = 0;  // are written as 0
  uint64_t ones = 0;
  uint64_t kept = 0;    // are written as the function has read them before
  uint64_t others = 0;  // may be written as anything
  // The variable or function whose address a "store" writes, if that is known.
  std::string name = {};

  friend bool operator<(const MemberChange &a, const MemberChange &b) {
    return std::tie(a.where, a.how, a.at, a.zeros, a.ones, a.kept, a.others,
                    a.name) < std::tie(b.where, b.how, b.at, b.zeros, b.ones,
                                       b.kept, b.others, b.name);
  }
};

// For people: "set_bit: atomic at 0 ones 4".
std::string Text(const MemberChange &change);

// What stores.h finds in a function: what may change the member there.
struct FunctionStores {
  // An instruction, and which of its operands has the address, or none of a
  // change of more than the member.
  using Site =
      std::pair<const Instruction *absl_nonnull, std::optional<size_t>>;

  const Function *absl_nullable function = nullptr;
  // Each getelementptr that goes through the member, as far as its beginning.
  std::vector<Instruction> starts = {};
  // By the parameter that the address is from, or none if the function names
  // the member.
  absl::btree_map<std::optional<size_t>, absl::btree_set<Site>> sites = {};
};

// What `function` and those that it calls change of the member that it names,
// which has `size` bytes.
absl::btree_set<MemberChange> ChangesBy(
    const absl::btree_map<std::string, FunctionStores> &stores,
    std::string_view function, uint64_t size);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_MEMBER_CHANGES_H_
