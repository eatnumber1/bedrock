// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_COVERAGE_ONLY_CLOSES_ONLY_CLOSES_H_
#define BEDROCK_TOOLS_COVERAGE_ONLY_CLOSES_ONLY_CLOSES_H_

#include <cstddef>
#include <string_view>

namespace bedrock {

// Whether `line` of C++ has only what closes a block or a call (`}`, `});`),
// and a comment after it at most. A coverage report can count such a line,
// while a program has no code of its own for it.
inline bool OnlyCloses(std::string_view line) {
  bool closes = false;
  for (size_t at = 0; at < line.size(); ++at) {
    switch (line[at]) {
      case '}':
      case ')':
      case ']':
        closes = true;
        break;
      case ' ':
      case '\t':
      case ';':
      case ',':
        break;
      case '/':
        return closes && at + 1 < line.size() && line[at + 1] == '/';
      default:
        return false;
    }
  }
  return closes;
}

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_COVERAGE_ONLY_CLOSES_ONLY_CLOSES_H_
