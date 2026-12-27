// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Prints the module in the file that is its argument, as crux-llvm reads it
// (crux.bzl, crux_module).
#include <cstddef>
#include <span>
#include <string>

#include "absl/base/nullability.h"
#include "absl/log/log.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/proof/narrow_integers.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/files.h"

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  constexpr int kUsage = 2;
  std::span<char *absl_nonnull> args =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  if (args.size() != 2) {
    LOG(ERROR) << "usage: narrow_integers MODULE.ll";
    return kUsage;
  }
  absl::StatusOr<std::string> module = bedrock::ReadFileToString(args[1]);
  if (!module.ok()) {
    LOG(ERROR) << module.status();
    return 1;
  }
  absl::PrintF("%s", bedrock::WidenNarrowIntegers(*module));
  return 0;
}
