// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs the check of wrap_binds.h on a linked program:
//
//   wrap_binds LLVM_NM OUT LABEL MACRO counted|uncounted PROGRAM LINKOPT...
//
// MACRO is what made the target LABEL. OUT is made, empty, if nothing is
// refused: an action of Bazel has to make a file. The exit code is 0 if nothing
// is refused, 3 if something is, and 2 if the symbols could not be read.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/whole_file.h"
#include "checks/wrap_binds.h"
#include "groundrules/refusal.h"

namespace {

// The exit codes: the program is refused, and the check could not be made.
constexpr int kRefused = 3;
constexpr int kNoVerdict = 2;
// Those that the usage above names before LINKOPT.
constexpr size_t kArguments = 6;

// The first of `arguments`, which it is taken from.
std::string TakeFirst(std::span<const std::string> &arguments) {
  std::string first = arguments.front();
  arguments = arguments.subspan(1);
  return first;
}

absl::StatusOr<std::vector<groundrules::Refusal>> Check(
    std::span<const std::string> arguments) {
  if (arguments.size() < kArguments) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "usage: wrap_binds LLVM_NM OUT LABEL MACRO counted|uncounted "
              "PROGRAM LINKOPT...";
  }
  std::string nm = TakeFirst(arguments);
  std::string out = TakeFirst(arguments);
  groundrules::WrapTarget target;
  target.label = TakeFirst(arguments);
  target.generator = TakeFirst(arguments);
  target.counts = TakeFirst(arguments) == "counted";
  std::string program = TakeFirst(arguments);
  target.linkopts.assign(arguments.begin(), arguments.end());

  std::vector<std::string> command = {nm, "-P", program};
  ASSIGN_OR_RETURN(bedrock::ProgramRun run,
                   bedrock::RunProgram(nm, command, bedrock::Capture::kOutput));
  if (run.wait_status != 0) {
    return bedrock::InternalErrorBuilder()
           << nm << " of " << program << " failed: " << run.output;
  }
  std::vector<groundrules::Refusal> refusals = groundrules::CheckWrapBinary(
      target, groundrules::ReadNmSymbols(run.output));
  if (refusals.empty()) RETURN_IF_ERROR(bedrock::WriteStringToFile(out, ""));
  return refusals;
}

}  // namespace

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  // The one place argv gets a length (bedrock/span_of.h).
  std::span<char *absl_nonnull> argv_span =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  std::vector<std::string> arguments(argv_span.begin() + 1, argv_span.end());
  absl::StatusOr<std::vector<groundrules::Refusal>> refusals = Check(arguments);
  if (!refusals.ok()) {
    absl::FPrintF(stderr, "wrap_binds: %s\n", refusals.status().ToString());
    return kNoVerdict;
  }
  absl::PrintF("%s", groundrules::Report(*refusals));
  return refusals->empty() ? 0 : kRefused;
}
