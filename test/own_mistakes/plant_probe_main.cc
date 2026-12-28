// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Writes a small program with its mistakes planted to the file that it is
// given, for planted_probe_test.cc:
// the first has it end with 0 instead of 7, and the second with 8.
#include <cstddef>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "bedrock/span_of.h"
#include "bedrock/whole_file.h"
#include "tools/own_mistakes/switched_mistakes.h"

int main(int argc, char *argv[]) {
  constexpr std::string_view kProbe = "int main() {\n  return 7;\n}\n";
  std::vector<bedrock::SwitchedMistake> mistakes =
      bedrock::FindMistakes(kProbe);
  int number = 0;
  for (bedrock::SwitchedMistake &mistake : mistakes) mistake.number = ++number;
  absl::Status written = bedrock::WriteStringToFile(
      bedrock::SpanOf(argv, static_cast<size_t>(argc))[1],
      bedrock::WithSwitches(kProbe, mistakes, 5));
  return written.ok() ? 0 : 1;
}
