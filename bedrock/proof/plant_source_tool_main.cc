// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/escaping.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_replace.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"

namespace {

absl::Status Plant(std::span<const std::string> args) {
  // The usage below names three arguments before any substitution pairs.
  constexpr size_t kFixedArgs = 3;
  if (args.size() < kFixedArgs || (args.size() - kFixedArgs) % 2 != 0) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "usage: plant_source_tool TARGET SOURCE OUTPUT [OLD NEW]...";
  }
  ASSIGN_OR_RETURN(std::string source, bedrock::ReadFileToString(args[1]));
  std::string result = source;
  for (size_t i = kFixedArgs; i < args.size(); i += 2) {
    std::string_view old = args[i];
    if (source.find(old) == std::string::npos ||
        absl::StrReplaceAll({{old, args[i + 1]}}, &result) == 0) {
      return bedrock::InvalidArgumentErrorBuilder()
             << args[0] << ": plant text not found: \"" << absl::CEscape(old)
             << "\"";
    }
  }
  return bedrock::WriteStringToFile(args[2], result);
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  auto args = bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::Status status = Plant(std::vector<std::string>(args.begin(), args.end()));
  if (!status.ok()) {
    absl::FPrintF(stderr, "%s\n", status.ToString());
    return 1;
  }
  return 0;
}
