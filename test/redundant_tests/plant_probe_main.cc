// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Writes code with its mistakes planted to the first file that it is given:
// that of the second, or else a small program for planted_probe_test.cc. The
// program's first mistake has it end with 0 instead of 7, the second with 8.
// The third argument is the program's limit for the kernel's memory, in KiB.
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/whole_file.h"
#include "tools/redundant_tests/switched_mistakes.h"

int main(int argc, char *argv[]) {
  auto args = bedrock::SpanOf(argv, static_cast<size_t>(argc));
  absl::StatusOr<std::string> code = "int main() {\n  return 7;\n}\n";
  if (args.size() > 2) code = bedrock::ReadFileToString(args[2]);
  if (!code.ok()) {
    absl::FPrintF(stderr, "%s\n", code.status().ToString());
    return 1;
  }
  std::vector<bedrock::SwitchedMistake> mistakes = bedrock::FindMistakes(*code);
  int number = 0;
  for (bedrock::SwitchedMistake &mistake : mistakes) mistake.number = ++number;
  bedrock::PlantedLimits limits = {.cpu_seconds = 2};
  constexpr size_t kLimitAt = 3;
  if (args.size() > kLimitAt &&
      !absl::SimpleAtoi(args[kLimitAt], &limits.kernel_kib)) {
    absl::FPrintF(stderr, "no number: %s\n", args[kLimitAt]);
    return 1;
  }
  absl::Status written = bedrock::WriteStringToFile(
      args[1], bedrock::WithSwitches(*code, mistakes, limits));
  if (written.ok()) return 0;
  absl::FPrintF(stderr, "%s\n", written.ToString());
  return 1;
}
