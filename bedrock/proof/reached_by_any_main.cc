// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// reached_by_any OUTPUT REPORT...: writes to OUTPUT the lines that one of the
// proofs' REPORTs says are reached (reached_lines.h, ReachedByAny).
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/proof/reached_lines.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/files.h"

namespace {

absl::Status Run(const std::string &output,
                 std::span<const std::string> paths) {
  std::vector<std::string> reports;
  for (const std::string &path : paths) {
    ASSIGN_OR_RETURN(reports.emplace_back(), bedrock::ReadFileToString(path));
  }
  return bedrock::WriteStringToFile(output, bedrock::ReachedByAny(reports));
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::vector<std::string> args(given.begin(), given.end());
  if (args.empty()) {
    absl::FPrintF(stderr, "usage: reached_by_any OUTPUT REPORT...\n");
    return 2;
  }
  absl::Status made = Run(args.front(), std::span(args).subspan(1));
  if (!made.ok()) {
    absl::FPrintF(stderr, "%s\n", made.ToString());
    return 1;
  }
  return 0;
}
