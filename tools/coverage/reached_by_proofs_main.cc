// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// reached_by_proofs REACHED... LCOV SOURCES OUTPUT: writes to OUTPUT the report
// LCOV with the lines that the proofs' reports REACHED name
// (reached_by_proofs.h). SOURCES is the directory that LCOV's paths start in.
// It prints how much that changed.
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/whole_file.h"
#include "tools/coverage/reached_by_proofs.h"

namespace {

absl::Status Run(std::string_view lcov_path, std::string_view sources,
                 std::string_view output,
                 std::span<const std::string> reports) {
  ASSIGN_OR_RETURN(std::string lcov, bedrock::ReadFileToString(lcov_path));
  std::string reached;
  for (std::string_view report : reports) {
    ASSIGN_OR_RETURN(std::string lines, bedrock::ReadFileToString(report));
    absl::StrAppend(&reached, lines);
  }
  ASSIGN_OR_RETURN(
      bedrock::CoverageWithProofs made,
      bedrock::AddReachedLines(lcov, reached, [&](std::string_view path) {
        return bedrock::ReadFileToString(absl::StrCat(sources, "/", path));
      }));
  absl::PrintF("%d lines that only proofs run, %d of their branches left out\n",
               made.lines_added, made.branches_left_out);
  return bedrock::WriteStringToFile(output, made.lcov);
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::vector<std::string> arguments(given.begin(), given.end());
  constexpr size_t kOthers = 3;  // LCOV, SOURCES and OUTPUT come last
  if (arguments.size() < kOthers) {
    absl::FPrintF(stderr,
                  "usage: reached_by_proofs REACHED... LCOV SOURCES OUTPUT\n");
    return 2;
  }
  std::span<const std::string> all = arguments;
  std::span<const std::string> others = all.last(kOthers);
  absl::Status made =
      Run(others[0], others[1], others[2], all.first(all.size() - kOthers));
  if (!made.ok()) {
    absl::FPrintF(stderr, "reached_by_proofs: %s\n", made.ToString());
    return 2;
  }
  return 0;
}
