// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Boots a guest that calls PrintSharedMemory, and keeps what it prints:
//
//   record_shared_memory RECORD UML_RUNNER [ARGUMENT...]
//
// A guest that fails fails the build, and its console is the message.
#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/shared_record.h"
#include "bedrock/whole_file.h"

namespace bedrock {
namespace {

absl::Status Record(const std::vector<std::string> &arguments) {
  constexpr size_t kLeast = 2;
  if (arguments.size() < kLeast) {
    return InvalidArgumentErrorBuilder()
           << "usage: record_shared_memory RECORD UML_RUNNER [ARGUMENT...]";
  }
  std::vector<std::string> argv(arguments.begin() + 1, arguments.end());
  // The guest's sockets are there, and a socket's path has room for 107 bytes
  // (unix(7)), so the name is short.
  ASSIGN_OR_RETURN(std::string here, syscalls::getcwd());
  ASSIGN_OR_RETURN(std::string directory, MakeTempDirectory(here, "_rec."));
  std::vector<std::pair<std::string, std::string>> environment = {
      {"TEST_TMPDIR", directory}, {"TEST_UNDECLARED_OUTPUTS_DIR", directory}};
  absl::StatusOr<ProgramRun> run = RunProgram(
      argv.front(), argv, Capture::kOutput, {.environment = environment});
  RemoveAll(directory);
  RETURN_IF_ERROR(run.status());
  if (run->wait_status != 0) {
    return InternalErrorBuilder() << "the guest failed:\n" << run->output;
  }
  ASSIGN_OR_RETURN(SharedRecord record, ParseSharedRecord(run->output),
                   _ << run->output);
  return WriteStringToFile(arguments.front(), RenderSharedRecord(record));
}

}  // namespace
}  // namespace bedrock

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::vector<std::string> arguments;
  for (std::string_view argument :
       bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1)) {
    arguments.emplace_back(argument);
  }
  absl::Status status = bedrock::Record(arguments);
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "record_shared_memory: %s\n", status.ToString());
  return 1;
}
