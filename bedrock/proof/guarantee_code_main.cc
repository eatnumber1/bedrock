// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes the source that proves the guarantees of a library (guarantee_code.h)
// to --output. The arguments are NAME=PATH of each file of it: the name that an
// #include has, empty for one that is not a header of its interface. An error
// if there is no guarantee, or one in a file with no name, which nothing would
// prove.
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "bedrock/proof/guarantee_code.h"
#include "bedrock/proof/named_arguments.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"

namespace {

absl::Status Run(std::span<const std::string> args) {
  ASSIGN_OR_RETURN(bedrock::NamedArguments arguments,
                   bedrock::ParseNamedArguments(args, {"output"}));
  std::vector<std::string> headers;
  std::vector<std::string> functions;
  for (std::string_view argument : arguments.rest) {
    std::pair<std::string, std::string> header =
        absl::StrSplit(argument, absl::MaxSplits('=', 1));
    ASSIGN_OR_RETURN(std::string text,
                     bedrock::ReadFileToString(header.second));
    ASSIGN_OR_RETURN(std::vector<std::string> guaranteed,
                     bedrock::GuaranteedIn(text));
    if (header.first.empty()) {
      if (guaranteed.empty()) continue;
      return bedrock::InvalidArgumentErrorBuilder()
             << header.second
             << " has a Guarantee and is not in `hdrs`, so nothing would prove "
                "it";
    }
    headers.push_back(header.first);
    functions.insert(functions.end(), guaranteed.begin(), guaranteed.end());
  }
  if (functions.empty()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "//bedrock:guarantee is in the deps, and no header has a "
              "Guarantee";
  }
  return bedrock::WriteStringToFile(arguments.Get("output"),
                                    bedrock::GuaranteeCode(headers, functions));
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::Status made = Run(std::vector<std::string>(args.begin(), args.end()));
  if (!made.ok()) {
    absl::FPrintF(stderr, "%s\n", made.ToString());
    return 1;
  }
  return 0;
}
