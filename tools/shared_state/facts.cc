// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/shared_state/facts.h"

#include <cstddef>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

// Before the number of the facts, on the last line.
constexpr std::string_view kEnd = "end\t";

}  // namespace

absl::Status AddFacts(std::string_view path, std::string_view text,
                      FactLines &facts) {
  std::vector<std::string_view> lines =
      absl::StrSplit(absl::StripSuffix(text, "\n"), '\n');
  std::string_view end = lines.back();
  lines.pop_back();
  size_t written = 0;
  bool whole = absl::ConsumePrefix(&end, kEnd) &&
               absl::SimpleAtoi(end, &written) && written == lines.size();
  if (!whole) {
    return FailedPreconditionErrorBuilder()
           << path << " does not have all of its facts";
  }
  facts.insert(lines.begin(), lines.end());
  return absl::OkStatus();
}

}  // namespace bedrock
