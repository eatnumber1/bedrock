// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes the text of a linked program, with the names that its structs lost
// (twins.h):
//   text_main [--proven=PROVEN] LLVM_DIS LINKED.bc OUT.ll FILE...
// Each FILE is the bitcode of one of the files that were linked. PROVEN is what
// a crux_proven wrote, which the text then has, too (crux_proofs.h).
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/strip.h"
#include "bedrock/equivalence/crux_proofs.h"
#include "bedrock/equivalence/twins.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/process.h"

namespace {

absl::StatusOr<std::string> TextOf(const std::string &dis,
                                   const std::string &file) {
  std::vector<std::string> argv = {dis, file, "-o", "-"};
  ASSIGN_OR_RETURN(bedrock::ProgramRun run,
                   bedrock::RunProgram(dis, argv, bedrock::Capture::kStdout));
  if (run.wait_status != 0) {
    return bedrock::InternalErrorBuilder()
           << dis << " " << file << " "
           << bedrock::DescribeWaitStatus(run.wait_status);
  }
  return std::move(run.output);
}

absl::Status Run(std::span<const std::string> arguments) {
  std::string proven;
  if (!arguments.empty()) {
    std::string_view file = arguments[0];
    if (absl::ConsumePrefix(&file, "--proven=")) {
      ASSIGN_OR_RETURN(proven, bedrock::ReadFileToString(file));
      arguments = arguments.subspan(1);
    }
  }
  // source: the line above that says how to call it: the files follow.
  constexpr size_t kFiles = 3;
  if (arguments.size() <= kFiles) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "[--proven=PROVEN] LLVM_DIS LINKED.bc OUT.ll FILE...";
  }
  const std::string &dis = arguments[0];
  ASSIGN_OR_RETURN(std::string linked, TextOf(dis, arguments[1]));
  bedrock::TwinFinder finder(linked);
  for (const std::string &file : arguments.subspan(kFiles)) {
    ASSIGN_OR_RETURN(std::string text, TextOf(dis, file));
    finder.Add(text);
  }
  absl::StrAppend(&linked, bedrock::kNamesWereRead,
                  bedrock::TwinLines(finder.twins()),
                  bedrock::CruxProofLines(bedrock::CruxProofsOf(proven)));
  return bedrock::WriteStringToFile(arguments[2], linked);
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::vector<std::string> arguments(given.begin(), given.end());
  absl::Status status = Run(arguments);
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "text: %s\n", status.ToString());
  return 1;
}
