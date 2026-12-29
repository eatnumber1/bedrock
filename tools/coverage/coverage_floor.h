// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_COVERAGE_COVERAGE_FLOOR_H_
#define BEDROCK_TOOLS_COVERAGE_COVERAGE_FLOOR_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"

namespace bedrock {

struct CoverageJudgement {
  bool passed = false;
  // A line for each directory of the floor, then one for each fault.
  std::string report = {};
};

// Compares `lcov`, the combined report of `bazel coverage`, with `floor`. Its
// lines each hold a directory with the percentages that the tests have to run,
// or a file (or a directory, with a `/`) that no test measures:
//
//   bedrock/ lines 97.25 branches 90.10
//   unmeasured bedrock/tsan_fork.cc
//   racy bedrock/hot_loop.cc
//
// A file (or a directory, with a `/`) is racy if its threads share counters
// that are not atomic, since atomic ones would make its tests too slow. A count
// of it that went below zero says how often its branch ran, near enough.
//
// Empty lines and those from `#` on say nothing. The .cc and .h files below the
// directory count, but not a test's own (*_test.cc, testonly/). It fails
//  - below the floor;
//  - where a .cc file of `sources` (the repository's files, a line each) that
//    counts has no line in the report, since the percentages leave it out,
//    unless `floor` names it as unmeasured;
//  - for an unmeasured file that is measured or gone: take it out of `floor`;
//  - where `old_floor`, the floor before the change, was higher, had a
//    directory more or had not named an unmeasured file, so that nobody lowers
//    it. A directory `proof_only/` may be new: only a prover runs its files. An
//    empty `old_floor` is no floor before this one, and allows any;
//  - for a directory of which the report has no line: its tests may have
//    stopped to report;
//  - for a count of a branch of 3 * 2^30 or more that is more than its line's:
//    that is a difference that went below 0 in llvm-cov, and says nothing;
//  - for a racy file that the report lacks.
// A floor or a report that cannot be read is an error.
absl::StatusOr<CoverageJudgement> JudgeCoverage(std::string_view lcov,
                                                std::string_view floor,
                                                std::string_view old_floor,
                                                std::string_view sources);

// The files, and the directories with a `/`, that a floor names.
struct FloorNames {
  std::vector<std::string> unmeasured;
  std::vector<std::string> racy;
};
absl::StatusOr<FloorNames> NamesInFloor(std::string_view floor);

// How often a branch of a racy file ran, if its count is more than its line's:
// `count`, the sum over several tests, without the 2^32 that each count below
// zero added. It may be below zero, for a branch that never ran.
int64_t WithoutWraps(int64_t count);

// Whether `name`, one of those names, stands for `file`.
bool NameStandsFor(std::string_view name, std::string_view file);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_COVERAGE_COVERAGE_FLOOR_H_
