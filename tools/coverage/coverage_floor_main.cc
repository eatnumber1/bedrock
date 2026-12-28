// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// coverage_floor LCOV FLOOR OLD_FLOOR SOURCES: fails if the tests run less of
// the code than FLOOR asks, or if FLOOR asks less than OLD_FLOOR
// (coverage_floor.h). OLD_FLOOR may be empty: the first floor has none before
// it. SOURCES is a file with what `git ls-files` prints. Exits with 1 for a
// report that fails, and with 2 if there is no judgement.
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/whole_file.h"
#include "tools/coverage/coverage_floor.h"

namespace {

absl::StatusOr<bedrock::CoverageJudgement> Judge(
    std::string_view lcov_path, std::string_view floor_path,
    std::string_view old_path, std::string_view sources_path) {
  ASSIGN_OR_RETURN(std::string lcov, bedrock::ReadFileToString(lcov_path));
  ASSIGN_OR_RETURN(std::string floor, bedrock::ReadFileToString(floor_path));
  ASSIGN_OR_RETURN(std::string old, bedrock::ReadFileToString(old_path));
  ASSIGN_OR_RETURN(std::string sources,
                   bedrock::ReadFileToString(sources_path));
  return bedrock::JudgeCoverage(lcov, floor, old, sources);
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> arguments =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  constexpr size_t kSources = 3;
  if (arguments.size() != kSources + 1) {
    absl::FPrintF(stderr,
                  "usage: coverage_floor LCOV FLOOR OLD_FLOOR SOURCES\n");
    return 2;
  }
  absl::StatusOr<bedrock::CoverageJudgement> judgement =
      Judge(arguments[0], arguments[1], arguments[2], arguments[kSources]);
  if (!judgement.ok()) {
    absl::FPrintF(stderr, "coverage_floor: %s\n",
                  judgement.status().ToString());
    return 2;
  }
  absl::PrintF("%s", judgement->report);
  return judgement->passed ? 0 : 1;
}
