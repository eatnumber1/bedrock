// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes the module that crux-llvm reads, from bitcode (crux_module.h). The
// arguments are the fields of CruxModule as --NAME=VALUE, then
// PATTERN=>REPLACEMENT for each rewrite.
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/proof/crux_module.h"
#include "bedrock/proof/named_arguments.h"
#include "bedrock/span_of.h"

namespace {

absl::Status Run(std::span<const std::string> args) {
  ASSIGN_OR_RETURN(bedrock::NamedArguments arguments,
                   bedrock::ParseNamedArguments(
                       args, {"as", "dis", "extract", "input", "library",
                              "link", "output", "ready"}));
  std::vector<bedrock::Rewrite> rewrites;
  rewrites.reserve(arguments.rest.size());
  for (std::string_view argument : arguments.rest) {
    ASSIGN_OR_RETURN(bedrock::Rewrite rewrite, bedrock::ParseRewrite(argument));
    rewrites.push_back(rewrite);
  }
  return bedrock::MakeCruxModule({.dis = arguments.Get("dis"),
                                  .as = arguments.Get("as"),
                                  .extract = arguments.Get("extract"),
                                  .link = arguments.Get("link"),
                                  .library = arguments.Get("library"),
                                  .ready = arguments.Get("ready") == "true",
                                  .rewrites = rewrites,
                                  .input = arguments.Get("input"),
                                  .output = arguments.Get("output")});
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
