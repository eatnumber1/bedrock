// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whether a test catches anything that another one misses. Mistakes are planted
// in the code that both run, one at a time, and the tests run on each. A test
// that catches a mistake which the other passes has a check of its own. One
// that never did, over many mistakes that the other caught, may be a duplicate:
// a reader has to say, because no list of mistakes has them all.
#ifndef BEDROCK_TOOLS_TEST_SIMILARITY_PLANTED_MISTAKES_H_
#define BEDROCK_TOOLS_TEST_SIMILARITY_PLANTED_MISTAKES_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/functional/function_ref.h"
#include "absl/status/statusor.h"
#include "tools/test_similarity/reached_code.h"
#include "weakens/command_runner.h"

namespace bedrock {

// An edit of one file: the bytes from `start` to `end` become `replacement`.
struct PlantedMistake {
  std::string file = {};
  int64_t line = 0;
  size_t start = 0;
  size_t end = 0;
  std::string replacement = {};
  // What it is, for the report.
  std::string what = {};
};

// Reads a list of mistakes as dircachefs's `mutate generate` writes it: a JSON
// array of objects with the members file, line, start, end, replacement,
// function and op.
absl::StatusOr<std::vector<PlantedMistake>> ParseMistakes(
    std::string_view json);

// Asks whether `test` is a duplicate of `in`: the labels of both.
struct TestPair {
  std::string test = {};
  std::string in = {};
};

// Reads pairs, one on a line: the last two words of it are `test` and `in`, so
// that lines of the ranking are pairs. Skips empty lines and those with a `#`
// first.
absl::StatusOr<std::vector<TestPair>> ParsePairs(std::string_view text);

struct PairVerdict {
  TestPair pair = {};
  // The first mistake that only `test` caught; empty if there is none.
  std::string only_test = {};
  // How many mistakes both caught, only `in` caught and neither caught.
  int both = 0;
  int only_in = 0;
  int neither = 0;
};

struct PlantOptions {
  // A clean git checkout that nobody else uses. The mistakes are planted here
  // and taken out again.
  std::string tree = {};
  // How to run Bazel's `test` there: the program, `test` and its flags.
  std::vector<std::string> bazel_test = {};
  // The most mistakes to plant.
  int limit = 0;
};

// Plants the mistakes on lines that both tests of an open pair ran, in an order
// that depends on the mistakes alone, and runs the tests of those pairs on
// each. A pair is closed by a mistake that only its `test` catches, twice in a
// row, so that a flaky test closes none. `reached` has the code of each test by
// its label. Calls `on_progress` with a line of text for each mistake. A
// mistake that does not build counts for nothing.
//
// `runner` starts its programs in the tree. It is an error if a test fails with
// no mistake planted, or if the tree is not clean.
absl::StatusOr<std::vector<PairVerdict>> JudgePairs(
    groundrules::CommandRunner &runner, const PlantOptions &options,
    const std::vector<TestPair> &pairs,
    const std::vector<PlantedMistake> &mistakes, const ReachedByTest &reached,
    absl::FunctionRef<void(std::string_view)> on_progress);

enum class TestOutcome { kPassed, kFailed, kUnknown };

// How the tests ended, by their labels, from what `bazel test` prints at its
// end. kUnknown: it did not build, or did not run.
absl::btree_map<std::string, TestOutcome> ParseOutcomes(
    std::string_view bazel_output);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TEST_SIMILARITY_PLANTED_MISTAKES_H_
