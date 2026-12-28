// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Stands in for git and Bazel in test_similarity_test, by the name `git`: the
// real ones need a repository and a build. `git status` prints nothing, as in a
// clean checkout. `git test ... LABEL...` says of each test how it ended, over
// the file lib/a.cc of the directory it starts in: //:small_test fails if that
// has an `s`.
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>

#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/whole_file.h"

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *argv[]) {
  std::span<char *const> arguments =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  if (arguments.empty() || std::string_view(arguments[0]) == "status") return 0;
  absl::StatusOr<std::string> code = bedrock::ReadFileToString("lib/a.cc");
  if (!code.ok()) {
    absl::FPrintF(stderr, "lib/a.cc: %s\n", code.status().ToString());
    return 2;
  }
  for (std::string_view word : arguments) {
    if (!absl::StartsWith(word, "//")) continue;
    bool failed = word == "//:small_test" && absl::StrContains(*code, 's');
    absl::PrintF("%s %s in 1s\n", word, failed ? "FAILED" : "PASSED");
  }
  return 0;
}
