// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes to OUTPUT the symbols that the bitcode ROOTS and REST both define
// (replaced_names.h).
#include <cstddef>
#include <span>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/proof/replaced_names.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/files.h"

namespace {

constexpr size_t kArguments = 5;  // the program, NM, ROOTS, REST, OUTPUT
constexpr size_t kNm = 1;
constexpr size_t kRoots = 2;
constexpr size_t kRest = 3;
constexpr size_t kOutput = 4;
constexpr int kUsage = 2;

absl::Status Write(std::string_view nm, std::string_view roots,
                   std::string_view rest, std::string_view output) {
  ASSIGN_OR_RETURN(bedrock::DefinedNames of_roots,
                   bedrock::NamesDefinedIn(nm, roots));
  ASSIGN_OR_RETURN(bedrock::DefinedNames of_rest,
                   bedrock::NamesDefinedIn(nm, rest));
  return bedrock::WriteStringToFile(output,
                                    bedrock::ReplacedNames(of_roots, of_rest));
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  if (args.size() != kArguments) {
    absl::FPrintF(stderr, "usage: replaced_names NM ROOTS REST OUTPUT\n");
    return kUsage;
  }
  absl::Status written =
      Write(args[kNm], args[kRoots], args[kRest], args[kOutput]);
  if (!written.ok()) {
    absl::FPrintF(stderr, "%s\n", written.ToString());
    return 1;
  }
  return 0;
}
