// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Finds the new test cases of a range of commits that nothing shows to be no
// duplicate: mistakes are planted in the code that they test, and one that a
// case catches and another misses shows that it does not repeat the other. The
// message of a commit can name one that the program does not think of
// (catches_lines.h).
//
// It compares a case with those of the unit tests that use the same files
// directly, up to ten, and up to four of those that run in a virtual machine
// (qemu_cc_test). A case of any other test is not judged.
#ifndef BEDROCK_TOOLS_OWN_MISTAKES_NEW_TESTS_H_
#define BEDROCK_TOOLS_OWN_MISTAKES_NEW_TESTS_H_

#include <string>
#include <string_view>
#include <vector>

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
// step, and for what is not judged.
absl::StatusOr<std::vector<Unproven>> FindUnproven(
    groundrules::CommandRunner &runner, const NewTestsOptions &options,
    absl::FunctionRef<void(std::string_view)> say);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_OWN_MISTAKES_NEW_TESTS_H_
