// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes what GlibcCodeSource gives:
//
//     glibc_code_main LIBC.SO.6 OUTPUT.cc
#include <cstddef>
#include <span>
#include <string>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/machine_code/glibc_code_source.h"
#include "bedrock/span_of.h"
#include "bedrock/whole_file.h"

namespace bedrock {
namespace {

absl::Status Main(std::string_view library, std::string_view output) {
  ASSIGN_OR_RETURN(std::string elf, ReadFileToString(library));
  ASSIGN_OR_RETURN(std::string source, GlibcCodeSource(elf));
  return WriteStringToFile(output, source);
}

}  // namespace
}  // namespace bedrock

// This program, LIBC.SO.6 and OUTPUT.cc.
constexpr size_t kArguments = 3;

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  if (args.size() != kArguments) {
    absl::PrintF("usage: glibc_code_main LIBC.SO.6 OUTPUT.cc\n");
    return 2;
  }
  absl::Status status = bedrock::Main(args[1], args[2]);
  if (status.ok()) return 0;
  absl::PrintF("%s: %s\n", args[1], status.ToString());
  return 1;
}
