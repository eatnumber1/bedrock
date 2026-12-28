// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which tests are variants of one another: the same checks on purpose, for
// another file system, kernel or option. Bazel knows, from two queries of the
// tests (README.md): `--output=location` says where each is declared, and
// `--output=graph --nograph:factored` what it is made of.
#ifndef BEDROCK_TOOLS_TEST_SIMILARITY_VARIANTS_H_
#define BEDROCK_TOOLS_TEST_SIMILARITY_VARIANTS_H_

#include <string>
#include <string_view>

#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/statusor.h"

namespace bedrock {

struct TestOrigin {
  // FILE:LINE:COLUMN. The targets of one list comprehension share it.
  std::string declared = {};
  // The *_test.cc files that the test is made of, by label.
  absl::btree_set<std::string> sources = {};
};
// By the test's label.
using TestOrigins = absl::flat_hash_map<std::string, TestOrigin>;

// Reads the output of both queries, one after the other in any order. An error
// if it has no location or no *_test.cc file, as when a query failed.
absl::StatusOr<TestOrigins> ParseOrigins(std::string_view queries);

// Whether the two are variants: one has every *_test.cc file of the other.
// Where either has no such file, whether they are declared in the same place.
// So tests that differ only by their arguments are variants, also where an
// argument chooses what is checked. Not of a test that `origins` lacks.
bool AreVariants(const TestOrigins &origins, std::string_view test,
                 std::string_view other);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TEST_SIMILARITY_VARIANTS_H_
