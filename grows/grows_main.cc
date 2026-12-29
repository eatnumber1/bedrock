// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Checks that no list that only shrinks grows without a `Grows:` trailer,
// over a range of commits (grows/grows.h):
//
//   bazel run @bedrock//grows:grows_tool --
//       --first=REV --last=REV [--workspace=DIR]
//
// Run it from the worktree that holds the branch. It prints the report the
// merge record quotes; the exit code is 0 for an accepted range and 3 for a
// refused one. 2 (usage, or the check could not be made) and 1 (a flag Abseil
// does not know) mean there is no verdict.
#include <string>

#include "absl/base/nullability.h"
#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/flags/usage.h"
#include "absl/strings/str_format.h"
#include "bedrock/environment.h"
#include "grows/grows_cli.h"
#include "weakens/process_runner.h"

// NOLINTBEGIN(misc-use-internal-linkage): the flag objects ABSL_FLAG defines
// are looked up by name from other translation units
// (absl::FindCommandLineFlag).
ABSL_FLAG(std::string, first, "", "The range's first commit (included).");
ABSL_FLAG(std::string, last, "", "The range's last commit.");
ABSL_FLAG(std::string, workspace, "",
          "The checkout to work in (default: $BUILD_WORKSPACE_DIRECTORY, "
          "which `bazel run` sets, else the current directory).");
// NOLINTEND(misc-use-internal-linkage)

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  absl::SetProgramUsageMessage(groundrules::kGrowsUsage);
  if (absl::ParseCommandLine(argc, argv).size() > 1) {
    absl::FPrintF(stderr, "%s", groundrules::kGrowsUsage);
    return 2;
  }
  groundrules::GrowsToolArgs args = {
      .first = absl::GetFlag(FLAGS_first),
      .last = absl::GetFlag(FLAGS_last),
      .workspace = absl::GetFlag(FLAGS_workspace)};
  auto environment = bedrock::ReadEnvironment();
  if (args.workspace.empty()) {
    args.workspace = environment["BUILD_WORKSPACE_DIRECTORY"];
  }
  groundrules::ProcessRunner runner(environment["PATH"]);
  groundrules::GrowsToolResult result = groundrules::RunGrowsTool(args, runner);
  absl::PrintF("%s", result.out);
  absl::FPrintF(stderr, "%s", result.err);
  return result.exit_code;
}
