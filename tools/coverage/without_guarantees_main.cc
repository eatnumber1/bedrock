// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// without_guarantees FUNCTIONS... LCOV OUTPUT: writes to OUTPUT the report LCOV
// without what the lists FUNCTIONS say that only a proof reads
// (without_guarantees.h).
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/whole_file.h"
#include "tools/coverage/without_guarantees.h"

namespace {

absl::Status Run(const std::string &lcov_path, const std::string &output,
                 std::span<const std::string> paths) {
  ASSIGN_OR_RETURN(std::string lcov, bedrock::ReadFileToString(lcov_path));
  std::vector<std::string> functions;
  for (const std::string &path : paths) {
    ASSIGN_OR_RETURN(functions.emplace_back(), bedrock::ReadFileToString(path));
  }
  ASSIGN_OR_RETURN(std::string without,
                   bedrock::WithoutGuarantees(lcov, functions));
  return bedrock::WriteStringToFile(output, without);
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::vector<std::string> arguments(given.begin(), given.end());
  constexpr size_t kOthers = 2;  // LCOV and OUTPUT come last
  if (arguments.size() <= kOthers) {
    absl::FPrintF(stderr,
                  "usage: without_guarantees FUNCTIONS... LCOV OUTPUT\n");
    return 2;
  }
  std::span<const std::string> all = arguments;
  std::span<const std::string> others = all.last(kOthers);
  absl::Status made =
      Run(others[0], others[1], all.first(all.size() - kOthers));
  if (!made.ok()) {
    absl::FPrintF(stderr, "without_guarantees: %s\n", made.ToString());
    return 2;
  }
  return 0;
}
