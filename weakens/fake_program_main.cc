// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The program that process_runner_test.cc runs, instead of one of the machine:
//
//   fake_program say WORD
//   fake_program both WORD WORD CODE   the second to standard error
//   fake_program fill BYTES
//   fake_program die
// include-cleaner looks for SIGKILL in <signal.h>, not <csignal>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the name's header.
#include <signal.h>

#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>

#include "absl/strings/numbers.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"

int main(int argc, char *argv[]) {
  std::span<char *const> arguments =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::string_view mode = arguments.empty() ? "" : arguments[0];
  if (mode == "say" && arguments.size() == 2) {
    absl::PrintF("%s\n", arguments[1]);
    return 0;
  }
  int code = 0;
  constexpr size_t kBothArguments = 4;  // both WORD WORD CODE
  if (mode == "both" && arguments.size() == kBothArguments &&
      absl::SimpleAtoi(arguments.back(), &code)) {
    absl::PrintF("%s\n", arguments[1]);
    // Before the other stream, as a shell's echo would.
    if (std::fflush(stdout) != 0) return 2;
    absl::FPrintF(stderr, "%s\n", arguments[2]);
    return code;
  }
  size_t size = 0;
  if (mode == "fill" && arguments.size() == 2 &&
      absl::SimpleAtoi(arguments[1], &size)) {
    absl::PrintF("%s", std::string(size, 'x'));
    return 0;
  }
  // Only a raise that failed returns.
  if (mode == "die" && raise(SIGKILL) != 0) return 1;
  return 2;
}
