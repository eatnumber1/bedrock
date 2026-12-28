// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which files of a project the pinned buildifier formats, and its runs.
#ifndef GROUNDRULES_FORMAT_BAZEL_FILES_H_
#define GROUNDRULES_FORMAT_BAZEL_FILES_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "checks/source_tree.h"
#include "weakens/command_runner.h"

namespace groundrules {

// The Bazel files of `tree`: each BUILD file, under any of its names, each
// MODULE.bazel and each .bzl file, but for those under a testdata/ directory.
std::vector<std::string> BazelFiles(const SourceTree &tree);

// Those of `files`, below the directory `root`, that buildifier would change or
// cannot parse. `buildifier` is the path of the program. An error if it fails
// for another reason.
absl::StatusOr<std::vector<std::string>> UnformattedBazelFiles(
    CommandRunner &runner, std::string_view buildifier, std::string_view root,
    const std::vector<std::string> &files);

// Formats `files`, below the directory `root`, in place.
absl::Status FormatBazelFiles(CommandRunner &runner,
                              std::string_view buildifier,
                              std::string_view root,
                              const std::vector<std::string> &files);

}  // namespace groundrules

#endif  // GROUNDRULES_FORMAT_BAZEL_FILES_H_
