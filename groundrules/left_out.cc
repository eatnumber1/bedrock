// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/left_out.h"

#include <string>
#include <string_view>
#include <utility>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"

namespace groundrules {

absl::StatusOr<LeftOut> ParseLeftOut(std::string_view text) {
  LeftOut left_out;
  for (std::string_view line :
       absl::StrSplit(text, '\n', absl::SkipWhitespace())) {
    std::pair<std::string_view, std::string_view> entry =
        absl::StrSplit(line, absl::MaxSplits(": ", 1));
    if (entry.first.empty() || entry.second.empty()) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "'" << line << "' is not RULE: REASON";
    }
    left_out.insert({absl::StrCat("docs/rules/", entry.first, ".md"),
                     std::string(entry.second)});
  }
  return left_out;
}

}  // namespace groundrules
