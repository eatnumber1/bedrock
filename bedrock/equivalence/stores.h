// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which functions of a whole program change a member of a struct, and which
// read it.
//
// A member is used by its name or with its whole struct, as places.h has it.
// So its address is made where a function names it, and is followed from there
// through registers, variables on the stack, and calls by name. Each function
// is read for what it does with an address that it is given, so a store in a
// helper is one of the caller that named the member, and not of every caller.
#ifndef BEDROCK_EQUIVALENCE_STORES_H_
#define BEDROCK_EQUIVALENCE_STORES_H_

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/member_changes.h"

namespace bedrock {

// From `low` to `high`, both with it.
struct AddressRange {
  uint64_t low = 0;
  uint64_t high = 0;
};

struct MemberStores {
  // For each function that names the member or changes its whole struct, where
  // the instructions are that may change it: in that function or in what it
  // calls, and what they store. Assembly may if it is given the address. What a
  // variable begins with is no change.
  absl::btree_map<std::string, absl::btree_set<MemberChange>> by = {};
  // What is left to prove for `by` to have all of them, such as "bytes F".
  // README.md says what each means.
  absl::btree_set<std::string> assumed = {};

  // For each function that names the member or reads its whole struct, the
  // functions in which it may be read. Assembly may if it is given the address.
  absl::btree_map<std::string, absl::btree_set<std::string>> reads = {};
  // Where the address goes on and is not followed, as `assumed` has it: who has
  // it from there may also read the member, and at any time.
  absl::btree_set<std::string> left = {};
  // What is left to prove for `reads` and `left` to have all, beside `assumed`.
  absl::btree_set<std::string> assumed_of_reads = {};
};

// Of member `member` of the struct `type`, such as "struct.ops". It is refused
// if some of the program was not read. Who asks says that no object lies in any
// of `no_objects`, and that what is in one of the variables `distances`, added
// to an address, leads to the same place in the copy of a CPU. With one of
// these at least, numbers are followed too, to tell what is an address.
absl::StatusOr<MemberStores> StoresOf(
    const Module &module, std::string_view type, size_t member,
    std::span<const AddressRange> no_objects = {},
    std::span<const std::string> distances = {});

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_STORES_H_
