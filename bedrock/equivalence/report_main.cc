// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Judges a report (equivalence.bzl):
//   report_main same REPORT          of equivalence_main
//   report_main mutants REPORT NAME...   of mutants_main, where the changes
//                                    NAME, and no others, are not found
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/files.h"

namespace {

// source: the line below that says how to call it.
constexpr size_t kKind = 1;
// source: the same line.
constexpr size_t kReport = 2;
// source: the same line.
constexpr size_t kNames = 3;
constexpr std::string_view kNotFound = "not found: ";

// Whether the lines name just what `expected` has, and one change was found.
bool IsExpected(std::string_view report,
                std::vector<std::string_view> expected) {
  std::vector<std::string_view> found;
  for (std::string_view line : absl::StrSplit(report, '\n')) {
    if (line.starts_with(kNotFound)) {
      found.push_back(line.substr(kNotFound.size()));
    }
  }
  absl::c_sort(found);
  absl::c_sort(expected);
  return found == expected && report.starts_with("found ") &&
         !report.starts_with("found 0 ");
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> arguments =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  if (arguments.size() < kNames) {
    absl::PrintF("usage: report_main same|mutants REPORT [NAME...]\n");
    return 1;
  }
  absl::StatusOr<std::string> report =
      bedrock::ReadFileToString(arguments[kReport]);
  if (!report.ok()) {
    absl::PrintF("%s\n", report.status().ToString());
    return 1;
  }
  absl::PrintF("%s", *report);
  std::span<char *absl_nonnull> names = arguments.subspan(kNames);
  bool is_right = std::string_view(arguments[kKind]) == "same"
                      ? names.empty() && report->starts_with("same\n")
                      : IsExpected(*report, {names.begin(), names.end()});
  if (!is_right) absl::PrintF("This is not as the test says.\n");
  return is_right ? 0 : 1;
}
