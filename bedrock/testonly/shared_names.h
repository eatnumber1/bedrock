// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What requests share, by name, in a test on the host: a shared_memory_test
// compares it with a list, and another test may hold it to something else.
#ifndef BEDROCK_TESTONLY_SHARED_NAMES_H_
#define BEDROCK_TESTONLY_SHARED_NAMES_H_

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "bedrock/testonly/shared_places.h"
#include "bedrock/testonly/shared_record.h"

namespace bedrock {

// A SharedRecord with who owns what is shared, for each order.
struct NamedRecord {
  std::string pair;
  std::array<SharedPlaces, kOrders> orders;
};

// The names in `records`, from the debug information of `program`, which they
// are of. It is read once for all.
absl::StatusOr<std::vector<NamedRecord>> NameRecords(
    const std::vector<SharedRecord> &records, std::string_view program);

// Those of a test that shared_memory_guest.bzl makes: what its guests printed.
absl::StatusOr<std::vector<NamedRecord>> ReadNamedRecords();

// Fails the test unless the list that it names has just these. The failure says
// how to correct the list.
void ExpectSharedList(const std::vector<NamedRecord> &records);

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_SHARED_NAMES_H_
