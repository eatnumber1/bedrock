// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Formats the Bazel files of a checkout, those that git tracks and those that
// are new and not ignored, with the pinned buildifier:
//
//   bazel run @bedrock//format
//
// A Bazel module below the root is a project of its own, and is left out: run
// the command there too. The exit code is 0, or 2 on an error.
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/environment.h"
#include "bedrock/status.h"
#include "checks/git_files.h"
#include "checks/source_tree.h"
#include "format/bazel_files.h"
#include "weakens/process_runner.h"

// NOLINTBEGIN(misc-use-internal-linkage): the flag objects ABSL_FLAG defines
// are looked up by name from other translation units
// (absl::FindCommandLineFlag).
ABSL_FLAG(std::string, buildifier, "", "The program (the BUILD file sets it).");
// NOLINTEND(misc-use-internal-linkage)

namespace {

constexpr int kError = 2;

absl::Status Format() {
  ASSIGN_OR_RETURN(auto environment, bedrock::ReadEnvironment());
  std::string root = environment["BUILD_WORKSPACE_DIRECTORY"];
  if (root.empty()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "run this with `bazel run`";
  }
  groundrules::ProcessRunner runner(environment["PATH"]);
  ASSIGN_OR_RETURN(groundrules::SourceTree tree,
                   groundrules::ReadCheckout(root, runner));
  std::vector<std::string> files =
      groundrules::BazelFiles(groundrules::WithoutNestedModules(tree));
  RETURN_IF_ERROR(groundrules::FormatBazelFiles(
      runner, absl::GetFlag(FLAGS_buildifier), root, files));
  absl::PrintF("format: %d Bazel files\n", files.size());
  return absl::OkStatus();
}

}  // namespace

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  absl::ParseCommandLine(argc, argv);
  absl::Status status = Format();
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "format: %s\n", status.ToString());
  return kError;
}
