// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The line of a commit message by which an author shows that a new test is not
// redundant, with a mistake that the program did not think of:
//
//   Catches: SUITE.CASE in FILE: `OLD` becomes `NEW`; kind: KIND
// or `NEW`; hangs; kind: KIND` if it hangs then. A test of the kernel catches
// no mistake of ours, and names the function that it pins:
//   Catches: SUITE.CASE pins the kernel's `FILE:FUNCTION` (Linux vVERSION)
// Either line may go on in indented ones.
#ifndef BEDROCK_TOOLS_REDUNDANT_TESTS_CATCHES_LINES_H_
#define BEDROCK_TOOLS_REDUNDANT_TESTS_CATCHES_LINES_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"

namespace bedrock {

struct NamedMistake {
  std::string test = {};
  std::string file = {};
  // Text of the file, which is there once, and what it becomes. A run of white
  // space in it is one space.
  std::string before = {};
  std::string after = {};
  // Whether the line says that the test hangs with it.
  bool hangs = false;
};

struct KernelFact {
  std::string test = {};
  // The citation, such as "`fs/open.c:filp_close` (Linux v6.18)".
  std::string function = {};
};

// The mistakes that the lines in `messages` name. An error names a line that is
// of neither form above.
absl::StatusOr<std::vector<NamedMistake>> ParseCatchesLines(
    std::string_view messages);

// The lines in `messages` of the second form.
std::vector<KernelFact> ParseKernelFacts(std::string_view messages);

// `text`, a file, with the mistake in it. An error if the file does not have
// the text once, whatever white space is in it.
absl::StatusOr<std::string> WithNamedMistake(std::string_view text,
                                             const NamedMistake &mistake);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_REDUNDANT_TESTS_CATCHES_LINES_H_
