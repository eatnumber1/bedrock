// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// runtime_options PROGRAM COPY: writes WithEveryRuntimeOption of PROGRAM.
#include <cstddef>
#include <cstdio>
#include <string>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/proof/runtime_options.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"

namespace {

absl::Status Copy(const std::string &program, const std::string &copy) {
  ASSIGN_OR_RETURN(std::string text, bedrock::ReadFileToString(program));
  ASSIGN_OR_RETURN(std::string patched,
                   bedrock::WithEveryRuntimeOption(std::move(text)));
  return bedrock::WriteStringToFile(copy, patched);
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  auto args = bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::Status status = args.size() == 2
                            ? Copy(args[0], args[1])
                            : bedrock::InvalidArgumentErrorBuilder()
                                  << "usage: runtime_options PROGRAM COPY";
  if (!status.ok()) {
    absl::FPrintF(stderr, "%s\n", status.ToString());
    return 1;
  }
  return 0;
}
