// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whether the functions that change a member of a struct are those that a
// specification lists, and no other.
//
// A change of which it is not known where in the member it is, or what it
// stores there, is one of each bit, so the list of each bit needs its function.
#ifndef BEDROCK_EQUIVALENCE_WHO_STORES_H_
#define BEDROCK_EQUIVALENCE_WHO_STORES_H_

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"
#include "bedrock/equivalence/stores.h"

namespace bedrock {

struct WhoStores {
  // Each change of what the specification asks for, for people.
  std::vector<std::string> changes = {};
  // Who is in no line, and who is in one and should not be.
  std::vector<std::string> failures = {};
  // What is left to prove for the lines to be true, each as `KIND NAME`, or for
  // a function that puts a bit back as it was `keeps STRUCT MEMBER:BIT NAME`.
  absl::btree_set<std::string> pairs = {};
};

// Of the whole of `program`. `spec` has only lines `stores`, `keeps` and
// `gives` (README.md). Assembly that has a stand-in is read as that
// (stand_ins.h). `no_objects` and `distances` are as StoresOf() has them.
absl::StatusOr<WhoStores> FindWhoStores(
    std::string_view program, std::string_view spec,
    std::span<const AddressRange> no_objects = {},
    std::span<const std::string> distances = {});

// Of `LOW-HIGH`, each a hexadecimal number.
absl::StatusOr<AddressRange> ParseRange(std::string_view text);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_WHO_STORES_H_
