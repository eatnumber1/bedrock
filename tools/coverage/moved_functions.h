// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The functions that a change only moves, to another file or another place.
#ifndef BEDROCK_TOOLS_COVERAGE_MOVED_FUNCTIONS_H_
#define BEDROCK_TOOLS_COVERAGE_MOVED_FUNCTIONS_H_

#include <string>
#include <string_view>
#include <vector>

namespace bedrock {

struct MovedFunction {
  std::string name;
  std::string old_file;
  int old_line = 0;
  std::string file;
  // Its lines there, the last one too.
  int first_line = 0;
  int last_line = 0;
};

// The functions that `diff` moves: a `git diff` of C and C++ files that has
// each changed file whole, as its context. The tokens of a moved function, from
// its type to its last brace, are those that it had, and so are the namespaces
// around it; comments and white space are no tokens. Each body that is gone
// from the old files stands for one that is new, so a copy whose original stays
// is not moved. Of several that are new, those with the fewest new lines are.
//
// It knows the functions outside of classes, which no `#if` is around or in. Of
// what else moves, a class or a constant, it says nothing.
std::vector<MovedFunction> MovedFunctionsOf(std::string_view diff);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_COVERAGE_MOVED_FUNCTIONS_H_
