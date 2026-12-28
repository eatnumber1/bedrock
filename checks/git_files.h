// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The files of a checkout, as git lists them.
#ifndef GROUNDRULES_CHECKS_GIT_FILES_H_
#define GROUNDRULES_CHECKS_GIT_FILES_H_

#include <string>

#include "absl/status/statusor.h"
#include "checks/source_tree.h"
#include "weakens/command_runner.h"

namespace groundrules {

// Reads the files of the checkout at `root` that git tracks, and those that it
// does not track yet and does not ignore. `runner` runs git.
//
// Which of them are binary is git's own judgement, "the file content
// identification used by Git" (git-ls-files(1), `--eol`): a NUL, a lone CR or
// control bytes. An empty file and a symbolic link are not.
absl::StatusOr<SourceTree> ReadCheckout(const std::string &root,
                                        CommandRunner &runner);

}  // namespace groundrules

namespace dcfs {
// NOLINTNEXTLINE(google-build-using-namespace): they moved out of dcfs.
using namespace groundrules;
}  // namespace dcfs

#endif  // GROUNDRULES_CHECKS_GIT_FILES_H_
