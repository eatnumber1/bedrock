// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/code_statements.h"

#include <cstddef>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/functional/function_ref.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "checks/comment_text.h"

namespace groundrules {
namespace {

// Where the statement around `at` begins.
size_t StatementBegin(std::string_view code, size_t at) {
  size_t begin = code.substr(0, at).find_last_of(";{}");
  begin = begin == std::string_view::npos ? 0 : begin + 1;
  while (begin < at &&
         absl::ascii_isspace(static_cast<unsigned char>(code[begin]))) {
    ++begin;
  }
  return begin;
}

}  // namespace

std::vector<std::string_view> CodeArguments(std::string_view list) {
  std::vector<std::string_view> arguments;
  int depth = 0;
  size_t start = 0;
  for (size_t at = 0; at < list.size(); ++at) {
    if (absl::StrContains("({[", list[at])) ++depth;
    if (absl::StrContains(")}]", list[at])) --depth;
    if (list[at] == ',' && depth == 0) {
      arguments.push_back(list.substr(start, at - start));
      start = at + 1;
    }
  }
  arguments.push_back(list.substr(start));
  return arguments;
}

int LineOfOffset(std::string_view code, size_t at) {
  return static_cast<int>(absl::c_count(code.substr(0, at), '\n')) + 1;
}

bool StatementHasComment(const CommentLines &comments, std::string_view code,
                         size_t begin, size_t end,
                         absl::FunctionRef<bool(std::string_view)> accepts) {
  int first = LineOfOffset(code, StatementBegin(code, begin));
  int last = LineOfOffset(code, end);
  for (auto line = comments.lower_bound(first);
       line != comments.end() && line->first <= last; ++line) {
    if (accepts(line->second.text)) return true;
  }
  for (int above = first - 1;; --above) {
    auto line = comments.find(above);
    if (line == comments.end() || !line->second.alone) return false;
    if (accepts(line->second.text)) return true;
  }
}

}  // namespace groundrules
