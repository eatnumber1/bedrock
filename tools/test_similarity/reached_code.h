// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// How much of the code that one test runs another test runs too, from the lcov
// file that `bazel coverage` leaves for each. It says where to look for two
// tests that check the same thing, and no more: a test can run the same code
// and check something else. planted_mistakes.h asks that.
#ifndef BEDROCK_TOOLS_TEST_SIMILARITY_REACHED_CODE_H_
#define BEDROCK_TOOLS_TEST_SIMILARITY_REACHED_CODE_H_

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/statusor.h"

namespace bedrock {

// The lines and the sides of branches that a test ran: `FILE:LINE` and
// `FILE:LINE:BLOCK:BRANCH`, and with Points::kTimes ` COUNT` after each.
using ReachedCode = absl::flat_hash_set<std::string>;

// What two tests must share to be alike.
enum class Points {
  kRan,    // the lines that they ran
  kTimes,  // and how often: for the cases of one suite, of which most run the
           // same lines
};

// By the test's name.
using ReachedByTest = absl::btree_map<std::string, ReachedCode>;

// What an lcov file says ran of the files whose paths begin with one of
// `prefixes`, where Bazel's sandbox is the root of a path. Not a test's own
// (*_test.cc, testonly/): two tests are not alike for the helpers that they
// share.
absl::StatusOr<ReachedCode> ParseReachedCode(
    std::string_view lcov, std::span<const std::string> prefixes,
    Points points = Points::kRan);

// What each test under `testlogs` ran, by the label of the test: Bazel's
// bazel-testlogs, where `bazel coverage` leaves a coverage.dat for each test,
// or for each shard of it, whose code is one. A label's package is taken to be
// all but the last directory of its path. Not a test that ran less than `least`
// lines and sides of the counted files.
absl::StatusOr<ReachedByTest> ReadTestLogs(
    std::string_view testlogs, std::span<const std::string> prefixes,
    size_t least);

// One test's code beside another's.
struct Containment {
  std::string test = {};
  std::string in = {};
  // The part of the code of `test` that `in` runs too, from 0 to 1. Each line
  // and side weighs log(tests / tests that run it): what every test runs, such
  // as a start, says nothing.
  double share = 0;
};

// The pairs with a share of `least` or more, the highest first. Of two tests
// it asks only whether the one that weighs less is in the other, and of two
// that weigh the same, the one whose name comes first.
std::vector<Containment> RankContainments(const ReachedByTest &reached,
                                          double least);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TEST_SIMILARITY_REACHED_CODE_H_
