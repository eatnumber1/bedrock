// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes to OUT whether those that change the members of SPEC are those that it
// lists (who_stores.h), as report_main reads it:
//   who_stores_main PROGRAM.ll SPEC OUT [LOW-HIGH|VARIABLE...]
// By who calls it, no object lies at an address from LOW to HIGH, and what is
// in VARIABLE leads from an address to the same place in the copy of a CPU. It
// fails only if it cannot tell: that somebody else does is an answer.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/equivalence/stores.h"
#include "bedrock/equivalence/who_stores.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"

namespace {

absl::Status Run(std::span<const std::string> arguments) {
  // source: the line above that says how to call it.
  constexpr size_t kCount = 3;
  if (arguments.size() < kCount) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "PROGRAM.ll SPEC OUT [LOW-HIGH|VARIABLE...]";
  }
  std::vector<bedrock::AddressRange> no_objects;
  std::vector<std::string> distances;
  for (const std::string &text : arguments.subspan(kCount)) {
    if (!absl::StartsWith(text, "0x")) {
      distances.push_back(text);
      continue;
    }
    ASSIGN_OR_RETURN(bedrock::AddressRange range, bedrock::ParseRange(text));
    no_objects.push_back(range);
  }
  ASSIGN_OR_RETURN(std::string program,
                   bedrock::ReadFileToString(arguments[0]));
  ASSIGN_OR_RETURN(std::string spec, bedrock::ReadFileToString(arguments[1]));
  ASSIGN_OR_RETURN(
      bedrock::WhoStores report,
      bedrock::FindWhoStores(program, spec, no_objects, distances));
  std::string out = report.failures.empty() ? "same\n" : "not proven\n";
  for (const std::string &failure : report.failures) {
    absl::StrAppend(&out, "  ", failure, "\n");
  }
  for (const std::string &change : report.changes) {
    absl::StrAppend(&out, "change: ", change, "\n");
  }
  for (const std::string &pair : report.pairs) {
    absl::StrAppend(&out, "pair: ", pair, "\n");
  }
  return bedrock::WriteStringToFile(arguments[2], out);
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::vector<std::string> arguments(given.begin(), given.end());
  absl::Status status = Run(arguments);
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "who_stores: %s\n", status.ToString());
  return 1;
}
