// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Finds new test cases of a commit range that nothing shows to be no duplicate:
// mistakes are planted in the code they test, and one that a case catches and
// another misses shows it does not repeat the other (or catches_lines.h).
//
// Compares a case with up to ten unit tests and four virtual-machine tests
// (qemu_cc_test) that use the same files directly. When no direct file changed
// and none has the test's name, files held only by testonly libraries are left
// out; if none is left, or for any other kind of test, its cases are not
// judged.
#ifndef BEDROCK_TOOLS_OWN_MISTAKES_NEW_TESTS_H_
#define BEDROCK_TOOLS_OWN_MISTAKES_NEW_TESTS_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/functional/function_ref.h"
#include "absl/status/statusor.h"
#include "tools/own_mistakes/checkouts.h"
#include "weakens/command_runner.h"

namespace bedrock {

// What --config=remote of .bazelrc asks for with --jobs.
inline constexpr int kJobs = 64;

struct NewTestsOptions {
  // The checkout. It has no change that is not committed, and nobody else uses
  // it: the mistakes are planted here and taken out again.
  std::string tree = {};
  // The range is what HEAD has and `base` has not.
  std::string base = {};
  // Bazel, with its startup options.
  std::vector<std::string> bazel = {"bazel"};
  // How many test files are judged at once, each in a checkout with an output
  // base of its own: `tree` and, beside it, those that are made in `scratch`
  // and removed again. The result is the same for every number.
  int workers = 1;
  // What all of them together ask of Bazel with --jobs, if more than one
  // judges.
  int jobs = kJobs;
  std::string scratch = "/tmp";
  // For each checkout that is made. Needed if `workers` is more than 1.
  RunnerIn runner_in = {};
};

// A new case that may repeat `others`.
struct Unproven {
  std::string test = {};
  std::string target = {};
  std::vector<std::string> others = {};
  // How many mistakes it caught, of how many.
  int caught = 0;
  int planted = 0;
  // With no mistake planted it fails, is skipped or does not run, so that none
  // says what it catches, and no Catches line names one that shows it.
  bool unseen = false;
};

// `runner` starts its programs in the tree. `say` gets a line of text for each
// step. `unjudged` gets a line, which `say` got too, for each file or test
// whose new cases are not judged for what the tree says of them. A case that a
// run gives no verdict of is among what is returned. An error if it cannot
// say, such as when a test fails or gave no result: what a machine or a time
// stands in the way of is never taken as passed.
absl::StatusOr<std::vector<Unproven>> FindUnproven(
    groundrules::CommandRunner &runner, const NewTestsOptions &options,
    absl::FunctionRef<void(std::string_view)> say,
    std::vector<std::string> *absl_nonnull unjudged);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_OWN_MISTAKES_NEW_TESTS_H_
