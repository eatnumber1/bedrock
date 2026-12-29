// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes the list of a library's functions (promise_list.h) to --output. The
// arguments are the bitcode of its files as text (llvm-dis), and --stand_ins is
// that of the stand-ins of its promises.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/proof/named_arguments.h"
#include "bedrock/proof/promise_list.h"
#include "bedrock/proof/stand_ins.h"
#include "bedrock/span_of.h"
#include "bedrock/whole_file.h"

namespace {

absl::Status Run(std::span<const std::string> args) {
  ASSIGN_OR_RETURN(bedrock::NamedArguments arguments,
                   bedrock::ParseNamedArguments(args, {"output", "stand_ins"}));
  absl::btree_set<std::string> defined;
  for (const std::string &file : arguments.rest) {
    ASSIGN_OR_RETURN(std::string module, bedrock::ReadFileToString(file));
    defined.merge(bedrock::FunctionsDefinedIn(module));
  }
  ASSIGN_OR_RETURN(std::string stand_ins,
                   bedrock::ReadFileToString(arguments.Get("stand_ins")));
  ASSIGN_OR_RETURN(absl::btree_set<std::string> promised,
                   bedrock::FunctionsWithStandIn(stand_ins));
  return bedrock::WriteStringToFile(arguments.Get("output"),
                                    bedrock::PromiseList(defined, promised));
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
