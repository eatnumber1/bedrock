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
#include "weakens/command_runner.h"

namespace bedrock {

struct NewTestsOptions {
  // The checkout. It has no change that is not committed, and nobody else uses
  // it: the mistakes are planted here and taken out again.
  std::string tree = {};
  // The range is what HEAD has and `base` has not.
  std::string base = {};
  // Bazel, with its startup options.
  std::vector<std::string> bazel = {"bazel"};
};

// A new case that may repeat `others`.
struct Unproven {
  std::string test = {};
  std::string target = {};
  std::vector<std::string> others = {};
  // How many mistakes it caught, of how many.
  int caught = 0;
  int planted = 0;
};

// `runner` starts its programs in the tree. `say` gets a line of text for each
// step, and for what is not judged. `unjudged` gets each new case that a
// `Catches` line names and that is not judged, as it does not pass. An error
// if it cannot say, such as when a test gave no result or takes too long: what
// a machine or a time stands in the way of is never taken as passed.
absl::StatusOr<std::vector<Unproven>> FindUnproven(
    groundrules::CommandRunner &runner, const NewTestsOptions &options,
    absl::FunctionRef<void(std::string_view)> say,
    std::vector<std::string> *absl_nonnull unjudged);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_OWN_MISTAKES_NEW_TESTS_H_
