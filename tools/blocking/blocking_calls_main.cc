// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Prints the calls that may block in the coroutines of a module
// (blocking_calls.h). The module's text is the standard input:
//
//   llvm-dis -o - MODULE.bc | blocking_calls LIST...
//
// Each LIST is one of KnownCalls, a later one over an earlier.
#include <fcntl.h>

#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "tools/blocking/blocking_calls.h"
#include "tools/blocking/call_graph.h"

namespace {

absl::Status Run(std::span<const std::string> lists) {
  dcfs::KnownCalls known;
  for (const std::string &path : lists) {
    ASSIGN_OR_RETURN(dcfs::FileDescriptor fd,
                     dcfs::syscalls::open(path, O_RDONLY));
    ASSIGN_OR_RETURN(std::string list, dcfs::ReadAll(fd));
    RETURN_IF_ERROR(known.Add(list));
  }
  ASSIGN_OR_RETURN(dcfs::FileDescriptor input,
                   dcfs::syscalls::open("/dev/stdin", O_RDONLY));
  ASSIGN_OR_RETURN(std::string module, dcfs::ReadAll(input));
  absl::PrintF("%s", dcfs::ReportText(dcfs::FindBlockingCalls(
                         dcfs::ReadCallGraph(module), known)));
  return absl::OkStatus();
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      dcfs::SpanOf(argv, static_cast<size_t>(argc));
  std::vector<std::string> lists(args.begin() + 1, args.end());
  if (absl::Status status = Run(lists); !status.ok()) {
    absl::FPrintF(stderr, "blocking_calls: %s\n", status.ToString());
    return 1;
  }
  return 0;
}
