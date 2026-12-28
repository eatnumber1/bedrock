// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Prints what keeps the work of coroutines from being bounded (bounded_work.h).
// WORK is what work_plugin.cc printed:
//
//   bounded_work WORK MOST_STEPS LIST...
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
#include "absl/strings/numbers.h"
#include "absl/strings/str_format.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "tools/blocking/blocking_calls.h"
#include "tools/bounded/bounded_work.h"

namespace {

absl::Status Run(const std::string &path_of_work, double most_steps,
                 std::span<const std::string> lists) {
  dcfs::KnownCalls known;
  for (const std::string &path : lists) {
    ASSIGN_OR_RETURN(dcfs::FileDescriptor fd,
                     dcfs::syscalls::open(path, O_RDONLY));
    ASSIGN_OR_RETURN(std::string list, dcfs::ReadAll(fd));
    RETURN_IF_ERROR(known.Add(list));
  }
  ASSIGN_OR_RETURN(dcfs::FileDescriptor input,
                   dcfs::syscalls::open(path_of_work, O_RDONLY));
  ASSIGN_OR_RETURN(std::string lines, dcfs::ReadAll(input));
  ASSIGN_OR_RETURN(dcfs::WorkOfProgram program, dcfs::ReadWork(lines));
  absl::PrintF("%s", dcfs::ReportText(
                         dcfs::FindUnboundedWork(program, known, most_steps)));
  return absl::OkStatus();
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      dcfs::SpanOf(argv, static_cast<size_t>(argc));
  double most_steps = 0;
  if (args.size() < 3 || !absl::SimpleAtod(args[2], &most_steps)) {
    absl::FPrintF(stderr, "usage: bounded_work WORK MOST_STEPS LIST...\n");
    return 1;
  }
  std::vector<std::string> lists(args.begin() + 3, args.end());
  if (absl::Status status = Run(args[1], most_steps, lists); !status.ok()) {
    absl::FPrintF(stderr, "bounded_work: %s\n", status.ToString());
    return 1;
  }
  return 0;
}
