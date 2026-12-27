// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs a program and writes both its outputs to a file, for an action of the
// build, which has no shell (tools/run_program.bzl):
//
//   capture OUTPUT LARGEST PROGRAM ARGUMENT...
//
// A status over LARGEST fails, with the output on standard error. Where LARGEST
// is `any` none does, and the last line of the file is "status: N". The program
// reads an empty standard input. A signal is its number and 128, as in a shell.
//
// No testonly: every C++ target depends on it through the lint.
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"

namespace {

// The arguments before the program's.
constexpr size_t kBeforeProgram = 2;
constexpr int kSignalled = 128;

absl::Status WriteFile(std::string_view path, std::string_view text) {
  constexpr mode_t kReadable = 0644;
  ASSIGN_OR_RETURN(
      bedrock::FileDescriptor fd,
      bedrock::syscalls::open(path, O_WRONLY | O_CREAT | O_TRUNC, kReadable));
  while (!text.empty()) {
    ASSIGN_OR_RETURN(size_t written,
                     bedrock::BackingWrite(fd, text.data(), text.size()));
    text.remove_prefix(written);
  }
  return absl::OkStatus();
}

// Whether the program did what it had to.
absl::StatusOr<bool> Run(std::span<const std::string> args) {
  int largest = 0;
  bool any = args.size() > kBeforeProgram && args[1] == "any";
  if (args.size() <= kBeforeProgram ||
      (!any && !absl::SimpleAtoi(args[1], &largest))) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "usage: capture OUTPUT LARGEST PROGRAM ARGUMENT...";
  }
  std::span<const std::string> argv = args.subspan(kBeforeProgram);
  ASSIGN_OR_RETURN(
      bedrock::ProgramRun run,
      bedrock::RunProgram(argv.front(), argv, bedrock::Capture::kOutput,
                          {.input = ""}));
  int status = WIFSIGNALED(run.wait_status)
                   ? kSignalled + WTERMSIG(run.wait_status)
                   : WEXITSTATUS(run.wait_status);
  if (any) absl::StrAppend(&run.output, "status: ", status, "\n");
  RETURN_IF_ERROR(WriteFile(args[0], run.output));
  if (any || status <= largest) return true;
  absl::FPrintF(stderr, "%s%s ended with %d\n", run.output, argv.front(),
                status);
  return false;
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::StatusOr<bool> done =
      Run(std::vector<std::string>(args.begin(), args.end()));
  if (!done.ok()) {
    absl::FPrintF(stderr, "capture: %s\n", done.status().ToString());
    return 1;
  }
  return *done ? 0 : 1;
}
