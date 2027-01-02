// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes the list of a library's functions (guarantee_list.h) to --output. The
// arguments are the bitcode of its files as text (llvm-dis), --stand_ins is
// that of the stand-ins of its guarantees, and --module that of the whole
// proof, which begins at the function --entry. Without --module the list has no
// variables.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/proof/guarantee_list.h"
#include "bedrock/proof/named_arguments.h"
#include "bedrock/proof/stand_ins.h"
#include "bedrock/span_of.h"
#include "bedrock/whole_file.h"

namespace {

absl::Status Run(std::span<const std::string> args) {
  ASSIGN_OR_RETURN(bedrock::NamedArguments arguments,
                   bedrock::ParseNamedArguments(
                       args, {"output", "stand_ins", "module", "entry"}));
  bedrock::Guarantees guarantees;
  for (const std::string &file : arguments.rest) {
    ASSIGN_OR_RETURN(std::string own, bedrock::ReadFileToString(file));
    guarantees.defined.merge(bedrock::FunctionsDefinedIn(own));
  }
  ASSIGN_OR_RETURN(std::string stand_ins,
                   bedrock::ReadFileToString(arguments.Get("stand_ins")));
  ASSIGN_OR_RETURN(guarantees.guaranteed,
                   bedrock::FunctionsWithStandIn(stand_ins));
  if (arguments.named.contains("module")) {
    ASSIGN_OR_RETURN(std::string module,
                     bedrock::ReadFileToString(arguments.Get("module")));
    ASSIGN_OR_RETURN(guarantees.globals, bedrock::GlobalsReachedFrom(
                                             arguments.Get("entry"), module));
  }
  return bedrock::WriteStringToFile(arguments.Get("output"),
                                    bedrock::GuaranteeList(guarantees));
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
