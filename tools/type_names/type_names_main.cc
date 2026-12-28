// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Writes the types that object files define (type_names.h) to OUT:
//
//   type_names LLVM_DWARFDUMP OUT OBJECT...
#include <cstddef>
#include <cstdlib>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/whole_file.h"
#include "tools/type_names/type_names.h"

namespace {

// Those that the usage above names before OBJECT.
constexpr size_t kArguments = 2;

absl::Status WriteTypes(std::span<const std::string> arguments) {
  if (arguments.size() < kArguments) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "usage: type_names LLVM_DWARFDUMP OUT OBJECT...";
  }
  const std::string &dwarfdump = arguments[0];
  absl::btree_set<bedrock::DefinedType> types;
  for (const std::string &object : arguments.subspan(kArguments)) {
    std::vector<std::string> command = {dwarfdump, "--debug-info", object};
    ASSIGN_OR_RETURN(
        bedrock::ProgramRun run,
        bedrock::RunProgram(dwarfdump, command, bedrock::Capture::kStdout));
    if (run.wait_status != 0) {
      return bedrock::InternalErrorBuilder()
             << dwarfdump << " of " << object << " failed";
    }
    types.merge(bedrock::TypesOf(run.output));
  }
  return bedrock::WriteStringToFile(arguments[1], bedrock::FormatTypes(types));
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
  absl::Status status = WriteTypes(arguments);
  if (status.ok()) return EXIT_SUCCESS;
  absl::FPrintF(stderr, "type_names: %s\n", status.ToString());
  return EXIT_FAILURE;
}
