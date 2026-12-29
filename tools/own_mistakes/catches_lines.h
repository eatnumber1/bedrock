// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The line of a commit message by which an author shows that a new test is no
// duplicate, with a mistake that the program did not think of:
//
//   Catches: SUITE.CASE in FILE: `OLD` becomes `NEW`; kind: KIND
//
// It may go on in lines that are indented.
#ifndef BEDROCK_TOOLS_OWN_MISTAKES_CATCHES_LINES_H_
#define BEDROCK_TOOLS_OWN_MISTAKES_CATCHES_LINES_H_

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
};

// The lines in `messages`. An error names one that is not of the form above.
absl::StatusOr<std::vector<NamedMistake>> ParseCatchesLines(
    std::string_view messages);

// `text`, a file, with the mistake in it. An error if the file does not have
// the text once, whatever white space is in it.
absl::StatusOr<std::string> WithNamedMistake(std::string_view text,
                                             const NamedMistake &mistake);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_OWN_MISTAKES_CATCHES_LINES_H_
