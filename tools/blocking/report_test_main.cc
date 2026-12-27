// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The main of a blocking_calls_test: fails unless the calls in a report
// (blocking_calls.h, ReportText) are those of the arguments.
//
//   report_test_main REPORT [COROUTINE -> CALL]...
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>

#include "absl/base/nullability.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/files.h"
#include "tools/blocking/report.h"

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      dcfs::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  if (args.empty()) {
    absl::FPrintF(stderr, "usage: report_test_main REPORT [CALL]...\n");
    return 1;
  }
  absl::StatusOr<std::string> report = dcfs::ReadFileToString(args.front());
  if (!report.ok()) {
    absl::FPrintF(stderr, "%s\n", report.status().ToString());
    return 1;
  }
  std::string problems =
      dcfs::ReportProblems(*report, {args.begin() + 1, args.end()});
  absl::FPrintF(stderr, "%s", problems);
  return problems.empty() ? 0 : 1;
}
