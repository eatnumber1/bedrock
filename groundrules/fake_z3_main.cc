// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Stands in for z3 in tests of what is refused: prints what its standard input
// has between `<<<` and `>>>`, which a test puts in a formula, and nothing if
// it has no such part.
#include <unistd.h>

#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"

int main() {
  // The standard input is a socket, which open(2) of /dev/stdin refuses.
  bedrock::BorrowedFd standard_input(STDIN_FILENO);
  absl::StatusOr<std::string> read = bedrock::ReadAll(standard_input.get());
  bedrock::LogIfFailed(read, "the question");
  std::string input = std::move(read).value_or("");
  constexpr std::string_view kStart = "<<<";
  size_t start = input.find(kStart);
  if (start != std::string::npos) {
    start += kStart.size();
    // Where a formula opens the part, it also closes it.
    size_t end = input.find(">>>", start);
    absl::FPrintF(stdout, "%s", input.substr(start, end - start));
  }
  return 0;
}
