// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A curl for tests. Its files are in $TEST_TMPDIR, or without one in the
// directory that it starts in. Its n-th run appends its arguments, environment
// and standard input to curl.record and answers by the file curl.reply.n: the
// first line of it is what to exit with, or KILL to end by SIGKILL, and the
// rest is what to print.
#include <fcntl.h>
// SIGKILL: misc-include-cleaner attributes the signal numbers to this C header.
// NOLINTNEXTLINE(modernize-deprecated-headers): it is defined here.
#include <signal.h>
#include <unistd.h>

#include <cstddef>
#include <cstdio>
#include <optional>
#include <string>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_replace.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_environment.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/whole_file.h"

namespace bedrock {
namespace {

// The record, one entry for each run that was.
absl::StatusOr<size_t> Runs(const std::string &record) {
  absl::StatusOr<std::string> text = ReadFileToString(record);
  if (absl::IsNotFound(text.status())) return 0;
  RETURN_IF_ERROR(text.status());
  size_t runs = 0;
  for (size_t at = text->find("\nEND\n"); at != std::string::npos;
       at = text->find("\nEND\n", at + 1)) {
    ++runs;
  }
  return runs;
}

// What to exit with.
absl::StatusOr<int> Answer() {
  std::optional<std::string> set = syscalls::getenv("TEST_TMPDIR");
  std::string directory = set.has_value() ? *set : std::string(".");
  std::string record = absl::StrCat(directory, "/curl.record");
  ASSIGN_OR_RETURN(size_t runs, Runs(record));
  ASSIGN_OR_RETURN(std::string arguments,
                   ReadFileToString("/proc/self/cmdline"));
  ASSIGN_OR_RETURN(std::string variables,
                   ReadFileToString("/proc/self/environ"));
  // The standard input is a socket, which open(2) of /dev/stdin refuses.
  BorrowedFd standard_input(STDIN_FILENO);
  ASSIGN_OR_RETURN(std::string input, ReadAll(standard_input.get()));
  std::string entry = absl::StrCat(
      "ARGV\n", absl::StrReplaceAll(arguments, {{std::string(1, '\0'), "\n"}}),
      "\nENV\n", absl::StrReplaceAll(variables, {{std::string(1, '\0'), "\n"}}),
      "\nSTDIN\n", input, "\nEND\n");
  // 0644: a file for the test to read.
  constexpr auto kMode = 0644;
  ASSIGN_OR_RETURN(
      FileDescriptor out,
      BackingOpenat(DirFd::kCwd, record, O_WRONLY | O_CREAT | O_APPEND, kMode));
  ASSIGN_OR_RETURN(size_t written,
                   BackingWrite(out, entry.data(), entry.size()));
  static_cast<void>(written);
  ASSIGN_OR_RETURN(
      std::string reply,
      ReadFileToString(absl::StrCat(directory, "/curl.reply.", runs + 1)));
  size_t newline = reply.find('\n');
  std::string first = reply.substr(0, newline);
  if (first == "KILL") {
    RETURN_IF_ERROR(syscalls::kill(syscalls::getpid(), SIGKILL));
  }
  int status = 0;
  if (!absl::SimpleAtoi(first, &status)) {
    return InvalidArgumentErrorBuilder()
           << "a reply starts with what to exit with";
  }
  absl::FPrintF(stdout, "%s", reply.substr(newline + 1));
  return status;
}

}  // namespace
}  // namespace bedrock

int main() {
  constexpr int kBroken = 99;
  absl::StatusOr<int> status = bedrock::Answer();
  if (!status.ok()) {
    absl::FPrintF(stderr, "fake curl: %v\n", status.status());
    return kBroken;
  }
  return *status;
}
