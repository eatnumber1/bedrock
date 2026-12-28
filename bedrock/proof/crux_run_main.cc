// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Runs crux-llvm (crux_run.h). The arguments are --programs=PATH,PATH,
// --limit=DURATION, --keep=WHAT, --output=FILE for its text and
// --measure=FILE, then `--`, the program and its own. For a second try also
// --second_after=DURATION, --seeded_z3=PATH and --z3=PATH (SecondTry).
//
// The proofs run this from @proof_runner, bedrock at a fixed commit: for a
// change here to reach them, move that pin (MODULE.bazel).
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/time/time.h"
#include "bedrock/proof/crux_run.h"
#include "bedrock/proof/named_arguments.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"

namespace {

// The least status that is a signal's, or the limit's: no verdict of the
// tool's.
constexpr int kNoVerdict = 128;

absl::StatusOr<int> Run(std::span<const std::string> args) {
  ASSIGN_OR_RETURN(bedrock::NamedArguments arguments,
                   bedrock::ParseNamedArguments(
                       args, {"keep", "limit", "measure", "output", "programs",
                              "second_after", "seeded_z3", "z3"}));
  std::string output = arguments.Get("output");
  bedrock::CruxRun run = {
      .argv = arguments.rest,
      .programs = absl::StrSplit(arguments.Get("programs"), ','),
      .scratch = absl::StrCat(output, ".build")};
  if (run.argv.empty() ||
      !absl::ParseDuration(arguments.Get("limit"), &run.limit)) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "crux_run needs a program and a --limit";
  }
  if (arguments.named.contains("second_after")) {
    run.second = bedrock::SecondTry{.seeded_z3 = arguments.Get("seeded_z3"),
                                    .z3 = arguments.Get("z3")};
    if (!absl::ParseDuration(arguments.Get("second_after"),
                             &run.second->after)) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "--second_after is not a duration";
    }
  }
  if (arguments.named.contains("keep")) run.keep = arguments.Get("keep");
  ASSIGN_OR_RETURN(bedrock::CruxOutput made, bedrock::RunCrux(run));
  RETURN_IF_ERROR(bedrock::WriteStringToFile(output, made.text));
  RETURN_IF_ERROR(
      bedrock::WriteStringToFile(arguments.Get("measure"), made.measure));
  return made.status;
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::StatusOr<int> status =
      Run(std::vector<std::string>(args.begin(), args.end()));
  if (!status.ok()) {
    absl::FPrintF(stderr, "%s\n", status.status().ToString());
    return 1;
  }
  if (*status >= kNoVerdict) {
    absl::FPrintF(stderr, "crux-llvm ended with %d: killed, or at its limit\n",
                  *status);
    return 1;
  }
  return 0;
}
